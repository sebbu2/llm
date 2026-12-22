use anyhow::{bail, Result};
use reqwest::header::RANGE;
use reqwest::{Client, ClientBuilder, StatusCode, Version};
use std::collections::HashMap;
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::Path;
use std::time::Duration;

pub fn build_client(cfg: &crate::config::EffectiveConfig) -> Result<Client> {
    let mut builder: ClientBuilder = Client::builder()
        .pool_max_idle_per_host(if cfg.no_pipelining { 1 } else { 8 })
        .tcp_keepalive(Some(Duration::from_secs(30)));

    match cfg.http_version.as_str() {
        "http1" | "http0.9" | "http1.0" | "http1.1" => {
            builder = builder.http1_only();
        }
        "http2" => {
            #[cfg(feature = "http2")]
            {
                builder = builder.http2_adaptive_window(true);
            }
            #[cfg(not(feature = "http2"))]
            {
                bail!("rebuild with --features http2 for HTTP/2 support (currently HTTP/0.9/1/1.1 only)");
            }
        }
        "http3" => {
            #[cfg(not(feature = "http3"))]
            {
                bail!("rebuild with --features http3 for QUIC/HTTP3 support");
            }
        }
        _ => {
            #[cfg(not(feature = "http2"))]
            {
                builder = builder.http1_only();
            }
        }
    }

    #[cfg(feature = "tls")]
    {
        if let Some(ref ca_path) = cfg.ca_cert_path {
            let pem = fs::read(ca_path)?;
            let cert = reqwest::Certificate::from_pem(&pem)?;
            builder = builder.add_root_certificate(cert);
        }

        if cfg.insecure_skip_verify {
            builder = builder.danger_accept_invalid_certs(true);
        }
    }

    #[cfg(not(feature = "tls"))]
    {
        if cfg.ca_cert_path.is_some() || cfg.insecure_skip_verify {
            bail!("TLS options require rebuilding with --features tls");
        }
    }

    Ok(builder.build()?)
}

fn coalesce_ranges(missing: &[&crate::manifest::ChunkEntry]) -> Vec<(u64, u64)> {
    if missing.is_empty() {
        return vec![];
    }
    let mut sorted: Vec<(u64, u64)> = missing
        .iter()
        .map(|c| (c.offset, c.offset + c.length))
        .collect();
    sorted.sort_unstable_by_key(|r| r.0);

    let mut merged = vec![sorted[0]];
    for (start, end) in sorted.into_iter().skip(1) {
        let last = merged.last_mut().unwrap();
        if start <= last.1 {
            last.1 = last.1.max(end);
        } else {
            merged.push((start, end));
        }
    }
    merged
}

#[cfg(feature = "http3")]
fn build_http3_root_store(cfg: &crate::config::EffectiveConfig) -> Result<rustls::RootCertStore> {
    let mut roots = rustls::RootCertStore::empty();

    if let Some(ref ca_path) = cfg.ca_cert_path {
        let pem = fs::read(ca_path)?;
        let mut reader = std::io::BufReader::new(pem.as_slice());
        let mut added = 0usize;
        for cert in rustls_pemfile::certs(&mut reader) {
            roots.add(cert?)?;
            added += 1;
        }
        if added == 0 {
            bail!("no PEM certificates found in {}", ca_path.display());
        }
        return Ok(roots);
    }

    // 1. Platform native store (also respects SSL_CERT_FILE / SSL_CERT_DIR)
    let native = rustls_native_certs::load_native_certs();
    let mut native_added = 0usize;
    for cert in native.certs {
        if roots.add(cert).is_ok() {
            native_added += 1;
        }
    }

    // 2. Fallback to Mozilla/WebPKI roots if native store is empty
    if native_added == 0 {
        roots.extend(webpki_roots::TLS_SERVER_ROOTS.iter().cloned());
    }

    Ok(roots)
}

#[cfg(feature = "http3")]
async fn fetch_range_http3(
    cfg: &crate::config::EffectiveConfig,
    url_str: &str,
    start: u64,
    finish: u64,
) -> Result<(u16, Vec<u8>)> {
    use bytes::Buf;
    use futures::future;
    use http::{Request, Uri};
    use std::net::ToSocketAddrs;
    use std::sync::Arc;

    let uri: Uri = url_str.parse()?;
    let host = uri
        .host()
        .ok_or_else(|| anyhow::anyhow!("missing host in URL"))?;
    let port = uri.port_u16().unwrap_or(443);
    let path_and_query = uri
        .path_and_query()
        .map(|pq| pq.as_str())
        .unwrap_or("/");

    let addr = (host, port)
        .to_socket_addrs()?
        .next()
        .ok_or_else(|| anyhow::anyhow!("failed to resolve {host}:{port}"))?;

    let mut tls_config = if cfg.insecure_skip_verify {
        rustls::ClientConfig::builder()
            .dangerous()
            .with_custom_certificate_verifier(Arc::new(SkipServerVerification))
            .with_no_client_auth()
    } else {
        let roots = build_http3_root_store(cfg)?;
        rustls::ClientConfig::builder()
            .with_root_certificates(roots)
            .with_no_client_auth()
    };
    tls_config.alpn_protocols = vec![b"h3".to_vec()];

    let quic_client_config = quinn::crypto::rustls::QuicClientConfig::try_from(tls_config)?;
    let mut endpoint = quinn::Endpoint::client("[::]:0".parse()?)?;
    endpoint.set_default_client_config(quinn::ClientConfig::new(Arc::new(quic_client_config)));

    let conn = endpoint.connect(addr, host)?.await?;
    let h3_conn = h3_quinn::Connection::new(conn);
    let (mut driver, mut send_request) = h3::client::new(h3_conn).await?;

    let driver_task = tokio::spawn(async move {
        let _: Result<(), _> = future::poll_fn(|cx| driver.poll_close(cx)).await;
    });

    let mut req_builder = Request::builder().method("GET").uri(path_and_query);
    if cfg.use_ranges {
        req_builder = req_builder.header("range", format!("bytes={start}-{finish}"));
    }
    let req = req_builder.body(())?;

    let mut stream = send_request.send_request(req).await?;
    stream.finish().await?;

    let resp = stream.recv_response().await?;
    let status = resp.status().as_u16();

    let mut body = Vec::new();
    while let Some(mut chunk) = stream.recv_data().await? {
        while chunk.has_remaining() {
            let bytes = chunk.chunk();
            body.extend_from_slice(bytes);
            let len = bytes.len();
            chunk.advance(len);
        }
    }

    driver_task.abort();
    Ok((status, body))
}

#[cfg(feature = "http3")]
#[derive(Debug)]
struct SkipServerVerification;

#[cfg(feature = "http3")]
impl rustls::client::danger::ServerCertVerifier for SkipServerVerification {
    fn verify_server_cert(
        &self,
        _end_entity: &rustls::pki_types::CertificateDer<'_>,
        _intermediates: &[rustls::pki_types::CertificateDer<'_>],
        _server_name: &rustls::pki_types::ServerName<'_>,
        _ocsp_response: &[u8],
        _now: rustls::pki_types::UnixTime,
    ) -> std::result::Result<rustls::client::danger::ServerCertVerified, rustls::Error> {
        Ok(rustls::client::danger::ServerCertVerified::assertion())
    }

    fn verify_tls12_signature(
        &self,
        _message: &[u8],
        _cert: &rustls::pki_types::CertificateDer<'_>,
        _dss: &rustls::DigitallySignedStruct,
    ) -> std::result::Result<rustls::client::danger::HandshakeSignatureValid, rustls::Error> {
        Ok(rustls::client::danger::HandshakeSignatureValid::assertion())
    }

    fn verify_tls13_signature(
        &self,
        _message: &[u8],
        _cert: &rustls::pki_types::CertificateDer<'_>,
        _sig: &rustls::DigitallySignedStruct,
    ) -> std::result::Result<rustls::client::danger::HandshakeSignatureValid, rustls::Error> {
        Ok(rustls::client::danger::HandshakeSignatureValid::assertion())
    }

    fn supported_verify_schemes(&self) -> Vec<rustls::SignatureScheme> {
        vec![
            rustls::SignatureScheme::RSA_PSS_SHA256,
            rustls::SignatureScheme::ECDSA_NISTP256_SHA256,
            rustls::SignatureScheme::ED25519,
        ]
    }
}

pub async fn download_manifest_chunks(
    cfg: &crate::config::EffectiveConfig,
    manifest: &crate::manifest::Manifest,
    base_url: &str,
    out_file: &Path,
) -> Result<()> {
    update_to_target_version(cfg, manifest, None, None, base_url, out_file).await
}

pub async fn update_to_target_version(
    cfg: &crate::config::EffectiveConfig,
    target_manifest: &crate::manifest::Manifest,
    base_file: Option<&Path>,
    base_manifest: Option<&crate::manifest::Manifest>,
    base_url: &str,
    out_file: &Path,
) -> Result<()> {
    #[cfg(not(feature = "tls"))]
    if base_url.to_ascii_lowercase().starts_with("https://") {
        bail!("HTTPS URL requires rebuilding with --features tls");
    }

    let client = build_client(cfg)?;
    if let Some(parent) = out_file.parent() {
        fs::create_dir_all(parent)?;
    }

    let mut out = OpenOptions::new()
        .create(true)
        .write(true)
        .truncate(true)
        .open(out_file)?;
    out.set_len(target_manifest.file_size)?;

    let local_index: HashMap<String, (u64, u64)> = match base_manifest {
        Some(m) => crate::manifest::index_local_chunks_from_manifest(m),
        None => HashMap::new(),
    };

    let mut reused_bytes = 0u64;
    if let Some(bf_path) = base_file {
        if !local_index.is_empty() {
            let mut src = File::open(bf_path)?;
            for chunk in &target_manifest.chunks {
                if let Some(&(old_off, old_len)) = local_index.get(&chunk.hash_hex) {
                    if old_len == chunk.length {
                        src.seek(SeekFrom::Start(old_off))?;
                        let mut buf = vec![0u8; chunk.length as usize];
                        src.read_exact(&mut buf)?;
                        out.seek(SeekFrom::Start(chunk.offset))?;
                        out.write_all(&buf)?;
                        reused_bytes += chunk.length;
                    }
                }
            }
        }
    }

    let missing = crate::manifest::diff_missing_chunks(target_manifest, &local_index);
    let merged_ranges = coalesce_ranges(&missing);

    eprintln!(
        "direct update: reused {} bytes locally, fetching {} missing chunk(s) in {} range request(s)",
        reused_bytes,
        missing.len(),
        merged_ranges.len()
    );

    for (start, end_excl) in merged_ranges {
        let finish = end_excl.saturating_sub(1);

        #[cfg(feature = "http3")]
        if cfg.http_version == "http3" {
            let (status_code, body) = fetch_range_http3(cfg, base_url, start, finish).await?;
            let status = StatusCode::from_u16(status_code)?;
            if status == StatusCode::PARTIAL_CONTENT {
                out.seek(SeekFrom::Start(start))?;
                out.write_all(&body)?;
                continue;
            } else if status == StatusCode::OK {
                out.seek(SeekFrom::Start(0))?;
                out.write_all(&body)?;
                break;
            } else {
                bail!("unexpected HTTP/3 status {status} for range {start}-{finish}");
            }
        }

        let mut req = client.get(base_url);
        match cfg.http_version.as_str() {
            "http1" | "http0.9" | "http1.0" | "http1.1" => {
                req = req.version(Version::HTTP_11);
            }
            "http2" => {
                #[cfg(feature = "http2")]
                {
                    req = req.version(Version::HTTP_2);
                }
            }
            _ => {
                #[cfg(not(feature = "http2"))]
                {
                    req = req.version(Version::HTTP_11);
                }
            }
        }
        if cfg.use_ranges {
            req = req.header(RANGE, format!("bytes={start}-{finish}"));
        }

        let resp = req.send().await?;
        let status = resp.status();
        let body = resp.bytes().await?;

        if status == StatusCode::PARTIAL_CONTENT {
            out.seek(SeekFrom::Start(start))?;
            out.write_all(&body)?;
        } else if status == StatusCode::OK {
            out.seek(SeekFrom::Start(0))?;
            out.write_all(&body)?;
            break;
        } else {
            bail!("unexpected HTTP status {status} for range {start}-{finish}");
        }
    }

    out.flush()?;
    Ok(())
}