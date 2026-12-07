using System.Runtime.ExceptionServices;

namespace DatPipe;

/// <summary>
/// Order-preserving fan-out for the per-record corpus exporters (issue #1669). Each item runs on
/// up to <see cref="Workers"/> threads and its result lands at the item's own index, so a caller
/// that merges the results in input order builds exactly what a serial loop builds.
/// RuntimeContentArchive.Write also sorts records by key, so an archive is byte-identical to a
/// serial run whatever the scheduling. DAT reads are safe to share: DatContainer reads positionally
/// and caches parsed objects in a ConcurrentDictionary.
/// </summary>
internal static class ParallelExport
{
    /// <summary>Thread cap; <c>--workers 1</c> runs every map serially.</summary>
    internal static int Workers { get; set; } = Environment.ProcessorCount;

    internal static TResult[] Map<TSource, TResult>(
        IReadOnlyList<TSource> items, Func<TSource, TResult> body)
    {
        var results = new TResult[items.Count];
        if (Workers <= 1 || items.Count < 2)
        {
            for (var index = 0; index < items.Count; ++index)
                results[index] = body(items[index]);
            return results;
        }
        // Every item runs even after one throws, and the lowest-index failure is the one
        // rethrown, so a failing export reports the same record a serial run would. Running
        // out of memory is the exception: no new item starts, and it is the one rethrown.
        var failures = new Exception?[items.Count];
        Parallel.For(0, items.Count, new ParallelOptions { MaxDegreeOfParallelism = Workers },
            (index, loop) =>
            {
                try
                {
                    results[index] = body(items[index]);
                }
                catch (Exception error)
                {
                    failures[index] = error;
                    if (error is OutOfMemoryException)
                        loop.Stop();
                }
            });
        var failure = Array.Find(failures, error => error is OutOfMemoryException) ??
            Array.Find(failures, error => error is not null);
        if (failure is not null)
            ExceptionDispatchInfo.Capture(failure).Throw();
        return results;
    }

    // Part of runtime-content-archive-self-test: results keep input order however the items
    // finish, the lowest-index failure is the one reported, and out of memory outranks it.
    internal static void SelfTest()
    {
        var saved = Workers;
        try
        {
            Workers = 4;
            var items = Enumerable.Range(0, 64).ToArray();
            var squares = Map(items, item =>
            {
                Thread.Sleep((64 - item) % 5);
                return item * item;
            });
            if (!squares.SequenceEqual(items.Select(item => item * item)))
                throw new InvalidOperationException("parallel export map reordered its results");
            try
            {
                Map(items, item => item is 9 or 40 ? throw new InvalidDataException($"item {item}") : item);
                throw new InvalidOperationException("parallel export map swallowed a failure");
            }
            catch (InvalidDataException error)
            {
                if (error.Message != "item 9")
                    throw new InvalidOperationException(
                        $"parallel export map reported {error.Message}, not the lowest-index failure");
            }
            try
            {
                Map(items, item => item switch
                {
                    9 => throw new InvalidDataException("item 9"),
                    40 => throw new OutOfMemoryException("item 40"),
                    _ => item,
                });
                throw new InvalidOperationException("parallel export map swallowed a failure");
            }
            catch (OutOfMemoryException)
            {
            }
            catch (InvalidDataException)
            {
                throw new InvalidOperationException(
                    "parallel export map reported an ordinary failure over running out of memory");
            }
        }
        finally
        {
            Workers = saved;
        }
    }
}
