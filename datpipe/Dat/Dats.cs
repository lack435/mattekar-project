namespace DatPipe.Dat;

/// <summary>The player's four DAT files, opened on first use by datpipe's own reader (issue #3982).
/// <see cref="Open"/> only records the folder; a command that never reads through this reader never
/// opens a file or walks a directory.</summary>
internal static class Dats
{
    private static Lazy<DatContainer>? PortalFile;
    private static Lazy<DatContainer?>? CellFile;
    private static Lazy<DatContainer?>? HighResFile;
    private static Lazy<DatContainer?>? LanguageFile;

    public static DatContainer Portal =>
        PortalFile?.Value ?? throw new InvalidOperationException("the DAT folder is not open");

    /// <summary>client_cell_1.dat, when the command opened the cell DAT.</summary>
    public static DatContainer? Cell => CellFile?.Value;

    /// <summary>client_highres.dat, when the install has one.</summary>
    public static DatContainer? HighRes => HighResFile?.Value;

    /// <summary>client_local_English.dat, when the install has one.</summary>
    public static DatContainer? Language => LanguageFile?.Value;

    /// <summary>client_highres.dat when it holds <paramref name="id"/>, else client_portal.dat: a
    /// high-resolution image replaces the portal one of the same id.</summary>
    public static DatContainer SourceOf(uint id) =>
        HighRes is { } highRes && highRes.Contains(id) ? highRes : Portal;

    /// <summary>The object <paramref name="id"/> from <see cref="SourceOf"/>, parsed once and kept.</summary>
    public static ObjectType Get<ObjectType>(uint id) where ObjectType : class, IDatObject<ObjectType> =>
        SourceOf(id).Get<ObjectType>(id);

    /// <summary>The first image that exists for a SurfaceTexture in the portal or high-res DAT.</summary>
    public static uint FindSurfaceTextureImageId(uint id) =>
        Portal.Get<ImgTex>(id).Textures.FirstOrDefault(IsTexturePresent);

    public static bool IsTexturePresent(uint id) =>
        (id >> 24) == 0x06 && (Portal.Contains(id) || (HighRes?.Contains(id) ?? false));

    /// <summary>The 0x06 image <paramref name="id"/> from <see cref="SourceOf"/>, or null when
    /// neither DAT holds it.</summary>
    public static RenderSurface? FindImage(uint id)
    {
        var source = SourceOf(id);
        return source.Contains(id) ? source.Read<RenderSurface>(id) : null;
    }

    /// <summary>Record the DAT folder, and the server overlay folder (issue #7539) whose records lie over it.</summary>
    public static void Open(string datDirectory, bool loadCell, string? overlayDirectory = null)
    {
        var directory = datDirectory;
        PortalFile = new Lazy<DatContainer>(() =>
            DatContainer.Open(Path.Combine(directory, "client_portal.dat"), overlayDirectory));
        CellFile = new Lazy<DatContainer?>(() =>
            loadCell ? OpenIfPresent(directory, "client_cell_1.dat", overlayDirectory) : null);
        HighResFile = new Lazy<DatContainer?>(() => OpenIfPresent(directory, "client_highres.dat", overlayDirectory));
        LanguageFile = new Lazy<DatContainer?>(() =>
            OpenIfPresent(directory, "client_local_English.dat", overlayDirectory));
    }

    private static DatContainer? OpenIfPresent(string directory, string name, string? overlayDirectory)
    {
        var path = Path.Combine(directory, name);
        return File.Exists(path) ? DatContainer.Open(path, overlayDirectory) : null;
    }
}
