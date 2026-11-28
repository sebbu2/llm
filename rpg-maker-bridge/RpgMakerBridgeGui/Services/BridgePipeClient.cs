using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;
using RpgMakerBridgeGui.Models;

namespace RpgMakerBridgeGui.Services;

public interface IBridgeClient
{
    string PipeName { get; set; }
    Task<string> EvalRawAsync(string rubyCode, CancellationToken ct = default);
    Task<T?> EvalJsonAsync<T>(string rubyCode, CancellationToken ct = default);
}

public sealed class NamedPipeBridgeClient : IBridgeClient
{
    private readonly SemaphoreSlim _ioLock = new(1, 1);

    public string PipeName { get; set; } = "RpgMakerBridge";

    public async Task<string> EvalRawAsync(string rubyCode, CancellationToken ct = default)
    {
        await _ioLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            using var pipe = new NamedPipeClientStream(".", PipeName, PipeDirection.InOut, PipeOptions.Asynchronous);
            await pipe.ConnectAsync(2500, ct).ConfigureAwait(false);

            string singleLineCode = string.Join("; ",
                rubyCode.Split(['\r', '\n'], StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries));

            byte[] reqBytes = Encoding.UTF8.GetBytes($"EVAL {singleLineCode}\n");
            await pipe.WriteAsync(reqBytes, ct).ConfigureAwait(false);
            await pipe.FlushAsync(ct).ConfigureAwait(false);

            using var reader = new StreamReader(pipe, Encoding.UTF8, detectEncodingFromByteOrderMarks: false, bufferSize: 65536, leaveOpen: true);
            string? line = await reader.ReadLineAsync(ct).ConfigureAwait(false);
            if (string.IsNullOrWhiteSpace(line))
                throw new IOException("Empty response from RpgMakerBridge pipe.");

            if (line.StartsWith("ERR:", StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException(line[4..].Trim());

            if (line.StartsWith("OK:", StringComparison.OrdinalIgnoreCase))
                return line[3..];

            return line;
        }
        finally
        {
            _ioLock.Release();
        }
    }

    public async Task<T?> EvalJsonAsync<T>(string rubyCode, CancellationToken ct = default)
    {
        string raw = await EvalRawAsync(rubyCode, ct).ConfigureAwait(false);

        if (raw.TrimStart().StartsWith('{'))
        {
            using var doc = JsonDocument.Parse(raw);
            if (doc.RootElement.TryGetProperty("error", out var errProp) &&
                errProp.ValueKind == JsonValueKind.String &&
                !string.IsNullOrWhiteSpace(errProp.GetString()))
            {
                throw new InvalidOperationException(errProp.GetString());
            }

            if (doc.RootElement.TryGetProperty("result", out var resProp))
            {
                if (resProp.ValueKind == JsonValueKind.Null)
                    return default;

                if (resProp.ValueKind == JsonValueKind.String)
                {
                    string? inner = resProp.GetString();
                    if (string.IsNullOrWhiteSpace(inner) || inner is "nil" or "null")
                        return default;
                    return JsonSerializer.Deserialize<T>(inner);
                }

                return resProp.Deserialize<T>();
            }
        }

        return JsonSerializer.Deserialize<T>(raw);
    }
}

public sealed class BridgePagedFetcher
{
    private readonly IBridgeClient _client;

    public BridgePagedFetcher(IBridgeClient client)
    {
        _client = client;
    }

    public async Task FetchAllActorsAsync(
        Func<ChunkEnvelope<ActorRosterDto>, Task> onPage,
        CancellationToken ct = default)
    {
        int cursor = 1;
        while (true)
        {
            ct.ThrowIfCancellationRequested();
            string script = RgssScripts.BuildRosterPageQuery(cursor);
            var page = await _client.EvalJsonAsync<ChunkEnvelope<ActorRosterDto>>(script, ct).ConfigureAwait(false);
            if (page is null)
                break;

            await onPage(page).ConfigureAwait(false);

            if (page.Done || page.NextCursor <= cursor)
                break;
            cursor = page.NextCursor;
        }
    }

    public async Task FetchActorDetailAsync(
        int actorId,
        Func<ActorDetailPacketDto, Task> onPage,
        CancellationToken ct = default)
    {
        int ivarCursor = 0;
        while (true)
        {
            ct.ThrowIfCancellationRequested();
            string script = RgssScripts.BuildActorDetailPageQuery(actorId, ivarCursor);
            var packet = await _client.EvalJsonAsync<ActorDetailPacketDto>(script, ct).ConfigureAwait(false);
            if (packet is null)
                break;

            await onPage(packet).ConfigureAwait(false);

            if (packet.Core is { Found: false })
                break;

            var ivars = packet.Ivars;
            if (ivars is null || ivars.Done || ivars.NextCursor <= ivarCursor)
                break;
            ivarCursor = ivars.NextCursor;
        }
    }

    public async Task FetchAllFlagsAsync(
        Func<FlagBundlePacketDto, Task> onPage,
        CancellationToken ct = default)
    {
        int sec = 0;
        int idx = 1;
        while (true)
        {
            ct.ThrowIfCancellationRequested();
            string script = RgssScripts.BuildBundledFlagsPageQuery(sec, idx);
            var packet = await _client.EvalJsonAsync<FlagBundlePacketDto>(script, ct).ConfigureAwait(false);
            if (packet is null)
                break;

            await onPage(packet).ConfigureAwait(false);

            if (packet.Done)
                break;

            if (packet.NextSec == sec && packet.NextIdx <= idx)
                break;

            sec = packet.NextSec;
            idx = packet.NextIdx;
        }
    }
}
