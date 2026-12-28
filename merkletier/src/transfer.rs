use anyhow::{bail, Result};
use reqwest::header::RANGE;
use reqwest::{Client, ClientBuilder, StatusCode, Version};
use std::collections::{HashMap, HashSet};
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

fn is_connection_refused_error(err: &anyhow::Error) -> bool {
    let msg = format!("{err:#}").to_ascii_lowercase();
    msg.contains("connection refused")
        || msg.contains("os error 10061") // Windows WSAECONNREFUSED
        || msg.contains("os error 111")   // Linux ECONNREFUSED
        || msg.contains("os error 61")    // macOS/BSD ECONNREFUSED
}

async fn send_with_refused_retry<F, Fut, T>(
    protocol_label: &str,
    max_retries: usize,
    mut op: F,
) -> Result<T>
where
    F: FnMut() -> Fut,
    Fut: std::future::Future<Output = Result<T>>,
{
    let mut attempt = 0usize;
    loop {
        match op().await {
            Ok(val) => return Ok(val),
            Err(err) => {
                if is_connection_refused_error(&err) {
                    if attempt < max_retries {
                        attempt += 1;
                        let backoff_ms = 250u64 * (1u64 << attempt.min(4));
                        eprintln!(
                            "{protocol_label}: connection refused, retrying ({attempt}/{max_retries}) in {backoff_ms}ms"
                        );
                        tokio::time::sleep(Duration::from_millis(backoff_ms)).await;
                        continue;
                    }
                    bail!("{protocol_label}: connection refused after {max_retries} retry(ies): {err}");
                }
                return Err(err);
            }
        }
    }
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

    let native = rustls_native_certs::load_native_certs();
    let mut native_added = 0usize;
    for cert in native.certs {
        if roots.add(cert).is_ok() {
            native_added += 1;
        }
    }

    if native_added == 0 {
        roots.extend(webpki_roots::TLS_SERVER_ROOTS.iter().cloned());
    }

    Ok(roots)
}

#[cfg(feature = "http3")]
async fn fetch_url_http3(
    cfg: &crate::config::EffectiveConfig,
    url_str: &str,
    range: Option<(u64, u64)>,
) -> Result<(u16, Vec<u8>)> {
    use bytes::Buf;
    use futures::future;
    use http::{Request, Uri};
    use std::net::ToSocketAddrs;
    use std::sync::Arc;
    use std::task::Poll;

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

    let provider = rustls::crypto::aws_lc_rs::default_provider();
    let mut tls_config = if cfg.insecure_skip_verify {
        rustls::ClientConfig::builder_with_provider(provider.into())
            .with_safe_default_protocol_versions()?
            .dangerous()
            .with_custom_certificate_verifier(Arc::new(SkipServerVerification))
            .with_no_client_auth()
    } else {
        let roots = build_http3_root_store(cfg)?;
        rustls::ClientConfig::builder_with_provider(provider.into())
            .with_safe_default_protocol_versions()?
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
        future::poll_fn(|cx| {
            let _ = driver.poll_close(cx);
            Poll::Ready(())
        })
        .await;
    });

    let mut req_builder = Request::builder().method("GET").uri(path_and_query);
    if let Some((start, finish)) = range {
        if cfg.use_ranges {
            req_builder = req_builder.header("range", format!("bytes={start}-{finish}"));
        }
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

async fn fetch_url_bytes(
    cfg: &crate::config::EffectiveConfig,
    client: &Client,
    url_str: &str,
    range: Option<(u64, u64)>,
) -> Result<(StatusCode, Vec<u8>)> {
    #[cfg(not(feature = "tls"))]
    if url_str.to_ascii_lowercase().starts_with("https://") {
        bail!("HTTPS URL requires rebuilding with --features tls");
    }

    #[cfg(feature = "http3")]
    if cfg.http_version == "http3" {
        let (code, body) = send_with_refused_retry("http3", 3, || {
            fetch_url_http3(cfg, url_str, range)
        })
        .await?;
        return Ok((StatusCode::from_u16(code)?, body));
    }

    let label = if cfg.http_version == "http2" {
        "http2"
    } else {
        "http1"
    };

    send_with_refused_retry(label, 3, || async {
        let mut req = client.get(url_str);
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
        if let Some((start, finish)) = range {
            if cfg.use_ranges {
                req = req.header(RANGE, format!("bytes={start}-{finish}"));
            }
        }
        let resp = req.send().await?;
        let status = resp.status();
        let body = resp.bytes().await?.to_vec();
        Ok((status, body))
    })
    .await
}

pub async fn update_to_target_version(
    cfg: &crate::config::EffectiveConfig,
    target_manifest: &crate::manifest::Manifest,
    base_file: Option<&Path>,
    base_manifest: Option<&crate::manifest::Manifest>,
    base_url: &str,
    bundle_urls: Option<&[String]>,
    out_file: &Path,
) -> Result<()> {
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

    let outboard_dir = cfg.state_dir.join("outboard");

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
                        let ob_path = outboard_dir.join(format!("{}.bao", chunk.hash_hex));
                        crate::bao_layer::verify_chunk_bao_and_blake3(
                            &buf,
                            &chunk.hash_hex,
                            &chunk.bao_root_hex,
                            ob_path.exists().then_some(ob_path.as_path()),
                        )?;
                        out.seek(SeekFrom::Start(chunk.offset))?;
                        out.write_all(&buf)?;
                        reused_bytes += chunk.length;
                    }
                }
            }
        }
    }

    let missing = crate::manifest::diff_missing_chunks(target_manifest, &local_index);
    let mut still_missing_hashes: HashSet<String> =
        missing.iter().map(|c| c.hash_hex.clone()).collect();

    // 1. Bundle fetching path (when --bundle-urls is provided)
    if let Some(urls) = bundle_urls {
        for b_url in urls {
            if still_missing_hashes.is_empty() {
                break;
            }
            let (status, body) = fetch_url_bytes(cfg, &client, b_url, None).await?;
            if status != StatusCode::OK {
                bail!("unexpected HTTP status {status} fetching bundle {b_url}");
            }
            let unpacked = crate::bundle::unpack_bundle_bytes(&body)?;
            for chunk in &missing {
                if !still_missing_hashes.contains(&chunk.hash_hex) {
                    continue;
                }
                if let Some(data) = unpacked.get(&chunk.hash_hex) {
                    let ob_path = outboard_dir.join(format!("{}.bao", chunk.hash_hex));
                    crate::bao_layer::verify_chunk_bao_and_blake3(
                        data,
                        &chunk.hash_hex,
                        &chunk.bao_root_hex,
                        ob_path.exists().then_some(ob_path.as_path()),
                    )?;
                    out.seek(SeekFrom::Start(chunk.offset))?;
                    out.write_all(data)?;
                    still_missing_hashes.remove(&chunk.hash_hex);
                }
            }
        }
    }

    // 2. Fallback / direct HTTP Range fetching for any remaining missing chunks
    let remaining_chunks: Vec<&crate::manifest::ChunkEntry> = missing
        .into_iter()
        .filter(|c| still_missing_hashes.contains(&c.hash_hex))
        .collect();
    let merged_ranges = coalesce_ranges(&remaining_chunks);

    eprintln!(
        "direct update: reused {} bytes locally, {} chunk(s) left for {} range request(s)",
        reused_bytes,
        remaining_chunks.len(),
        merged_ranges.len()
    );

    let mut full_file_fallback = false;
    for (start, end_excl) in merged_ranges {
        let finish = end_excl.saturating_sub(1);
        let (status, body) =
            fetch_url_bytes(cfg, &client, base_url, Some((start, finish))).await?;

        if status == StatusCode::PARTIAL_CONTENT {
            out.seek(SeekFrom::Start(start))?;
            out.write_all(&body)?;
        } else if status == StatusCode::OK {
            out.seek(SeekFrom::Start(0))?;
            out.write_all(&body)?;
            full_file_fallback = true;
            break;
        } else {
            bail!("unexpected HTTP status {status} for range {start}-{finish}");
        }
    }

    out.flush()?;

    // 3. Final verification of every target chunk in out_file
    let mut reader = File::open(out_file)?;
    for chunk in &target_manifest.chunks {
        reader.seek(SeekFrom::Start(chunk.offset))?;
        let mut buf = vec![0u8; chunk.length as usize];
        reader.read_exact(&mut buf)?;
        let ob_path = outboard_dir.join(format!("{}.bao", chunk.hash_hex));
        crate::bao_layer::verify_chunk_bao_and_blake3(
            &buf,
            &chunk.hash_hex,
            &chunk.bao_root_hex,
            ob_path.exists().then_some(ob_path.as_path()),
        )?;
    }

    let computed_root = crate::bao_layer::compute_layer2_root(&target_manifest.chunks);
    if computed_root != target_manifest.merkle_root_hex {
        bail!(
            "Layer 2 root mismatch: expected {}, got {}",
            target_manifest.merkle_root_hex,
            computed_root
        );
    }

    if full_file_fallback {
        eprintln!("note: server ignored Range and returned full file (200 OK)");
    }

    Ok(())
}
