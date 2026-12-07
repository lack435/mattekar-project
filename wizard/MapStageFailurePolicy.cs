using System.IO;

namespace ACSetupWizard;

/// <summary>Maps the optional map stage onto the wizard's existing exit contract.</summary>
public static class MapStageFailurePolicy
{
    public static int ExitCode(Exception exception, bool callerCancellationRequested)
    {
        if (callerCancellationRequested && ContainsCancellation(exception))
        {
            return -1;
        }
        if (exception is InvalidDataException or SetupRefusalException
            or FileNotFoundException
            or DirectoryNotFoundException)
        {
            return 2;
        }
        return 1;
    }

    private static bool ContainsCancellation(Exception exception)
    {
        if (exception is OperationCanceledException)
        {
            return true;
        }
        if (exception is AggregateException aggregate)
        {
            return aggregate.InnerExceptions.Any(ContainsCancellation);
        }
        return exception.InnerException is not null
            && ContainsCancellation(exception.InnerException);
    }
}
