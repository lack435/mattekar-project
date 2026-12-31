using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal sealed class RecordingValidator : IMapPairValidator
{
    private readonly Action<string, string>? _action;

    public RecordingValidator(Action<string, string>? action = null)
    {
        _action = action;
    }

    public int Calls { get; private set; }

    public Task ValidateAsync(
        string packPath, string identityPath, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        Calls++;
        _action?.Invoke(packPath, identityPath);
        return Task.CompletedTask;
    }
}

internal sealed class TestBaseActivation : IBaseUpdateActivation
{
    private readonly HashSet<string> _committed = new(StringComparer.Ordinal);

    public int CurrentMapFormat { get; init; } = MapArtifactDownloader.MaximumCompiledMapFormat;
    public int RequiredMapFormat { get; init; } = MapArtifactDownloader.MaximumCompiledMapFormat;
    public bool HasPendingUpdate { get; init; } = true;
    public bool ThrowOnActivate { get; init; }
    public bool ThrowOnRollback { get; init; }
    public bool InitiallyCommitted { get; init; }
    public int ValidateCalls { get; private set; }
    public int ActivateCalls { get; private set; }
    public int RollbackCalls { get; private set; }

    public Task ValidateReadyAsync(CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        ValidateCalls++;
        return Task.CompletedTask;
    }

    public Task ActivateAsync(string transactionId, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        ActivateCalls++;
        if (ThrowOnActivate)
        {
            throw new IOException("synthetic base activation failure");
        }
        _committed.Add(transactionId);
        return Task.CompletedTask;
    }

    public Task<bool> IsCommittedAsync(
        string transactionId, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        return Task.FromResult(InitiallyCommitted || _committed.Contains(transactionId));
    }

    public Task RollbackAsync(string transactionId, CancellationToken cancellationToken)
    {
        RollbackCalls++;
        if (ThrowOnRollback)
        {
            throw new IOException("synthetic base rollback failure");
        }
        _committed.Remove(transactionId);
        return Task.CompletedTask;
    }
}

internal sealed class TestDirectory : IDisposable
{
    /// <summary>Every folder a test makes is in here.</summary>
    public static string Root { get; } =
        System.IO.Path.Combine(System.IO.Path.GetTempPath(), "mattekar-map-download-tests");

    public TestDirectory()
    {
        Path = System.IO.Path.Combine(Root, Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(Path);
    }

    public string Path { get; }

    public void Dispose()
    {
        if (Directory.Exists(Path))
        {
            Directory.Delete(Path, recursive: true);
        }
    }
}

internal sealed record ReceivedRequest(string Target, IReadOnlyDictionary<string, string> Headers)
{
    public string? Header(string name) => Headers.TryGetValue(name, out string? value) ? value : null;
}

internal sealed class RedirectedResponseHandler : HttpMessageHandler
{
    private readonly byte[] _body;

    public RedirectedResponseHandler(byte[] body)
    {
        _body = body;
    }

    protected override Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        HttpResponseMessage response = new(HttpStatusCode.OK)
        {
            Content = new ByteArrayContent(_body),
            RequestMessage = new HttpRequestMessage(
                HttpMethod.Get, "http://127.0.0.1/redirected-manifest.json"),
        };
        return Task.FromResult(response);
    }
}

internal sealed class CatalogResponseHandler : HttpMessageHandler
{
    private readonly byte[] _body;
    private readonly Uri _finalUri;

    public CatalogResponseHandler(byte[] body, string finalUri)
    {
        _body = body;
        _finalUri = new Uri(finalUri);
    }

    protected override Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
        {
            Content = new ByteArrayContent(_body),
            RequestMessage = new HttpRequestMessage(HttpMethod.Get, _finalUri),
        });
    }
}

internal sealed class TimeoutThenSuccessHandler : HttpMessageHandler
{
    private readonly byte[] _pack;
    private readonly byte[] _identity;
    private int _packAttempts;

    public TimeoutThenSuccessHandler(byte[] pack, byte[] identity)
    {
        _pack = pack;
        _identity = identity;
    }

    protected override Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        bool isPack = request.RequestUri?.AbsolutePath.EndsWith("/pack", StringComparison.Ordinal)
            == true;
        if (isPack && Interlocked.Increment(ref _packAttempts) == 1)
        {
            return Task.FromException<HttpResponseMessage>(
                new TaskCanceledException("synthetic transport timeout", new TimeoutException()));
        }

        byte[] body = isPack ? _pack : _identity;
        HttpResponseMessage response = new(HttpStatusCode.OK)
        {
            Content = new ByteArrayContent(body),
            RequestMessage = request,
        };
        response.Headers.ETag = new System.Net.Http.Headers.EntityTagHeaderValue("\"synthetic-v1\"");
        return Task.FromResult(response);
    }
}

internal sealed class ScriptedHttpServer : IAsyncDisposable
{
    private readonly TcpListener _listener;
    private readonly IReadOnlyList<Func<ReceivedRequest, NetworkStream, Task>> _handlers;
    private readonly ConcurrentQueue<ReceivedRequest> _requests = new();

    public ScriptedHttpServer(IReadOnlyList<Func<ReceivedRequest, NetworkStream, Task>> handlers)
    {
        _handlers = handlers;
        _listener = new TcpListener(IPAddress.Loopback, 0);
        _listener.Start();
        int port = ((IPEndPoint)_listener.LocalEndpoint).Port;
        BaseUrl = $"http://127.0.0.1:{port}/";
        Completion = RunAsync();
    }

    public string BaseUrl { get; }
    public Task Completion { get; }
    public IReadOnlyCollection<ReceivedRequest> Requests => _requests.ToArray();

    public async ValueTask DisposeAsync()
    {
        _listener.Stop();
        try
        {
            await Completion;
        }
        catch (SocketException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
    }

    private async Task RunAsync()
    {
        foreach (Func<ReceivedRequest, NetworkStream, Task> handler in _handlers)
        {
            using TcpClient client = await _listener.AcceptTcpClientAsync();
            await using NetworkStream stream = client.GetStream();
            ReceivedRequest request = await ReadRequestAsync(stream);
            _requests.Enqueue(request);
            Console.WriteLine($"HTTP: {request.Target} Range={request.Header("Range") ?? "-"} "
                + $"If-Range={request.Header("If-Range") ?? "-"}");
            await handler(request, stream);
        }
        _listener.Stop();
    }

    private static async Task<ReceivedRequest> ReadRequestAsync(NetworkStream stream)
    {
        List<byte> bytes = new();
        byte[] one = new byte[1];
        while (bytes.Count < 16 * 1024)
        {
            int read = await stream.ReadAsync(one);
            if (read == 0)
            {
                throw new IOException("HTTP client disconnected before sending request headers");
            }
            bytes.Add(one[0]);
            int count = bytes.Count;
            if (count >= 4 && bytes[count - 4] == '\r' && bytes[count - 3] == '\n'
                && bytes[count - 2] == '\r' && bytes[count - 1] == '\n')
            {
                string text = Encoding.ASCII.GetString(bytes.ToArray());
                string[] lines = text.Split("\r\n", StringSplitOptions.None);
                string[] requestLine = lines[0].Split(' ');
                Dictionary<string, string> headers = new(StringComparer.OrdinalIgnoreCase);
                foreach (string line in lines.Skip(1))
                {
                    int colon = line.IndexOf(':');
                    if (colon > 0)
                    {
                        headers[line[..colon].Trim()] = line[(colon + 1)..].Trim();
                    }
                }
                return new ReceivedRequest(requestLine[1], headers);
            }
        }
        throw new IOException("HTTP request headers exceeded the test-server bound");
    }
}
