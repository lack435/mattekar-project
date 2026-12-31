using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Text;

namespace ACSetupWizard;

internal sealed record BoundedProcessResult(int ExitCode, string StandardOutput, string StandardError);

/// <summary>Runs a child with bounded captured output, cancellation, and a hard deadline.</summary>
internal static class BoundedProcessRunner
{
    private static readonly TimeSpan TerminationGrace = TimeSpan.FromSeconds(5);

    /// <summary>How many times longer a child may take: more than 1 beside a game, where it runs slowly and is held still at times.</summary>
    internal static int Patience { get; set; } = 1;

    public static async Task<BoundedProcessResult> RunAsync(
        ProcessStartInfo start,
        int maximumStandardOutputCharacters,
        int maximumStandardErrorCharacters,
        TimeSpan maximumDuration,
        string label,
        CancellationToken cancellationToken)
    {
        start.UseShellExecute = false;
        start.RedirectStandardOutput = true;
        start.RedirectStandardError = true;
        start.CreateNoWindow = true;
        using Process process = new() { StartInfo = start };
        try
        {
            if (!process.Start())
            {
                throw new IOException($"{label} process did not start");
            }
        }
        catch (InvalidOperationException exception)
        {
            throw new IOException($"{label} process could not be started", exception);
        }
        catch (Win32Exception exception)
        {
            throw new IOException($"{label} process could not be started", exception);
        }
        ProcessSpeed.RunAtFullSpeed(process);

        maximumDuration *= Patience;
        using CancellationTokenSource bounded =
            CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        bounded.CancelAfter(maximumDuration);
        int outputOverflow = 0;
        Action overflow = () =>
        {
            Interlocked.Exchange(ref outputOverflow, 1);
            TryKill(process);
            bounded.Cancel();
        };
        Task<string> standardOutput = ReadTailAsync(
            process.StandardOutput, maximumStandardOutputCharacters, overflow,
            bounded.Token);
        Task<string> standardError = ReadTailAsync(
            process.StandardError, maximumStandardErrorCharacters, overflow,
            bounded.Token);
        Task<string[]> captured = Task.WhenAll(standardOutput, standardError);
        using CancellationTokenRegistration registration =
            bounded.Token.Register(() => TryKill(process));

        string[] streams;
        try
        {
            await process.WaitForExitAsync(bounded.Token);
            streams = await captured.WaitAsync(bounded.Token);
        }
        catch (OperationCanceledException)
        {
            TryKill(process);
            try
            {
                await process.WaitForExitAsync(CancellationToken.None)
                    .WaitAsync(TerminationGrace);
            }
            catch (TimeoutException exception)
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (Volatile.Read(ref outputOverflow) != 0)
                {
                    throw new IOException(
                        $"{label} output exceeded its compiled bound and the process "
                        + "did not terminate within 5 seconds",
                        exception);
                }
                throw new TimeoutException(
                    $"{label} exceeded {maximumDuration.TotalMinutes:N0} minutes and "
                    + "did not terminate within 5 seconds",
                    exception);
            }
            try
            {
                await captured.WaitAsync(TerminationGrace);
            }
            catch (Exception exception) when (exception is
                OperationCanceledException or TimeoutException)
            {
            }
            cancellationToken.ThrowIfCancellationRequested();
            if (Volatile.Read(ref outputOverflow) != 0)
            {
                throw new IOException($"{label} output exceeded its compiled bound");
            }
            throw new TimeoutException(
                $"{label} exceeded {maximumDuration.TotalMinutes:N0} minutes");
        }
        string output = streams[0];
        string error = streams[1];
        cancellationToken.ThrowIfCancellationRequested();
        if (Volatile.Read(ref outputOverflow) != 0)
        {
            throw new IOException($"{label} output exceeded its compiled bound");
        }
        if (bounded.IsCancellationRequested)
        {
            throw new TimeoutException(
                $"{label} exceeded {maximumDuration.TotalMinutes:N0} minutes");
        }
        return new BoundedProcessResult(process.ExitCode, output, error);
    }

    private static async Task<string> ReadTailAsync(
        StreamReader reader,
        int maximumCharacters,
        Action overflow,
        CancellationToken cancellationToken)
    {
        if (maximumCharacters <= 0)
        {
            throw new ArgumentOutOfRangeException(nameof(maximumCharacters));
        }
        char[] buffer = new char[Math.Min(4096, maximumCharacters)];
        StringBuilder tail = new(maximumCharacters);
        bool exceeded = false;
        while (true)
        {
            int count = await reader.ReadAsync(buffer.AsMemory(), cancellationToken);
            if (count == 0)
            {
                return tail.ToString();
            }
            if (!exceeded && tail.Length + count > maximumCharacters)
            {
                exceeded = true;
                overflow();
            }
            int discard = tail.Length + count - maximumCharacters;
            if (discard > 0)
            {
                tail.Remove(0, discard);
            }
            tail.Append(buffer, 0, count);
        }
    }

    private static void TryKill(Process process)
    {
        try
        {
            if (!process.HasExited)
            {
                process.Kill(entireProcessTree: true);
            }
        }
        catch (InvalidOperationException)
        {
        }
        catch (Win32Exception)
        {
        }
    }
}
