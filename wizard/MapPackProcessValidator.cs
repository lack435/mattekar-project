using System.Diagnostics;
using System.IO;
using System.Text;

namespace ACSetupWizard;

/// <summary>
/// Production adapter for the P1A deep ACMP validator. The Python tool remains
/// the format authority; the wizard supplies bounded process handling and maps a
/// confirmed-invalid exit to InvalidDataException for the staging contract.
/// </summary>
public sealed class MapPackProcessValidator : IMapPairValidator
{
    public const int InvalidArtifactExitCode = 20;
    public const int TransientFailureExitCode = 21;
    public static readonly TimeSpan MaximumValidationDuration = TimeSpan.FromMinutes(10);
    private const int MaximumDiagnosticCharacters = 64 * 1024;
    private readonly string _pythonExecutable;
    private readonly string _validatorScript;

    public MapPackProcessValidator(string pythonExecutable, string validatorScript)
    {
        _pythonExecutable = pythonExecutable;
        _validatorScript = Path.GetFullPath(validatorScript);
    }

    public async Task ValidateAsync(
        string packPath, string identityPath, CancellationToken cancellationToken)
    {
        if (Path.IsPathFullyQualified(_pythonExecutable) && !File.Exists(_pythonExecutable))
        {
            throw new FileNotFoundException(
                "map validator Python executable was not found", _pythonExecutable);
        }
        if (!File.Exists(_validatorScript))
        {
            throw new FileNotFoundException(
                "map validator script was not found", _validatorScript);
        }

        ProcessStartInfo start = new()
        {
            FileName = _pythonExecutable,
            WorkingDirectory = Path.GetDirectoryName(_validatorScript)!,
        };
        start.ArgumentList.Add(_validatorScript);
        start.ArgumentList.Add("validate");
        start.ArgumentList.Add(Path.GetFullPath(packPath));
        start.ArgumentList.Add("--identity");
        start.ArgumentList.Add(Path.GetFullPath(identityPath));

        BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
            start, MaximumDiagnosticCharacters, MaximumDiagnosticCharacters,
            MaximumValidationDuration, "map pack validation", cancellationToken);
        if (result.ExitCode != 0)
        {
            string diagnostic = DiagnosticTail(result.StandardOutput, result.StandardError);
            string message = "map pack validator failed"
                + (diagnostic.Length == 0 ? "" : $": {diagnostic}");
            if (result.ExitCode == InvalidArtifactExitCode)
            {
                throw new InvalidDataException(message);
            }
            throw new IOException(message);
        }
    }

    private static string DiagnosticTail(string standardOutput, string standardError)
    {
        StringBuilder combined = new();
        if (!string.IsNullOrWhiteSpace(standardError))
        {
            combined.Append(standardError.Trim());
        }
        if (!string.IsNullOrWhiteSpace(standardOutput))
        {
            if (combined.Length > 0)
            {
                combined.AppendLine();
            }
            combined.Append(standardOutput.Trim());
        }
        if (combined.Length <= MaximumDiagnosticCharacters)
        {
            return combined.ToString();
        }
        return combined.ToString(combined.Length - MaximumDiagnosticCharacters,
            MaximumDiagnosticCharacters);
    }
}
