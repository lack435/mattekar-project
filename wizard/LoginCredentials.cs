using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

namespace ACSetupWizard;

/// <summary>
/// The lobby's saved passwords, which Windows Credential Manager keeps under a name made from the install's folder
/// (AcLobbyCredentials::TargetName in the AcBridge plugin). A move copies each one to the new folder's name inside the
/// Credential Manager: Windows' own record is written back under the other name, so no password is ever read into a
/// string, a file or a log here.
/// </summary>
internal static class LoginCredentials
{
    private const string Prefix = "Mattekar/Login/";
    private const uint Generic = 1;
    private const int NotFound = 1168;

    /// <summary>The name prefix of the accounts saved for an install. The game hashes the folder with forward slashes,
    /// A-Z lowered; the first default folder has no hash.</summary>
    internal static string PrefixFor(string root)
    {
        string full = Uninstaller.FullRoot(root);
        if (PlayerLayout.IsLegacyRoot(full))
        {
            return Prefix;
        }
        string normal = string.Concat(full.Replace('\\', '/').Select(letter => char.IsAsciiLetterUpper(letter) ? (char)(letter | 0x20) : letter));
        return $"{Prefix}{Convert.ToHexString(SHA1.HashData(Encoding.UTF8.GetBytes(normal)))}/";
    }

    /// <summary>Copy every password saved for the install at from to the one at to; returns how many.</summary>
    internal static int Copy(string from, string to) => ForEach(PrefixFor(from), (pointer, account) =>
    {
        Credential credential = Marshal.PtrToStructure<Credential>(pointer);
        IntPtr name = Marshal.StringToCoTaskMemUni(PrefixFor(to) + account);
        try
        {
            credential.TargetName = name;
            if (!CredWriteW(ref credential, 0))
            {
                throw new System.IO.IOException($"Windows did not save a password for the new folder: {new Win32Exception().Message}");
            }
        }
        finally
        {
            Marshal.FreeCoTaskMem(name);
        }
    });

    /// <summary>Forget the passwords saved for from that to also has.</summary>
    internal static int RemoveCopied(string from, string to)
    {
        HashSet<string> kept = [];
        ForEach(PrefixFor(to), (_, account) => kept.Add(account));
        return ForEach(PrefixFor(from), (_, account) =>
        {
            if (kept.Contains(account))
            {
                CredDeleteW(PrefixFor(from) + account, Generic, 0);
            }
        });
    }

    /// <summary>Whether a password may be saved for the install at root: also true when Windows does not say, so
    /// that the player is told rather than left with one unawares.</summary>
    internal static bool MayHaveAny(string root)
    {
        try
        {
            return ForEach(PrefixFor(root), (_, _) => { }) > 0;
        }
        catch (System.IO.IOException)
        {
            return true;
        }
    }

    /// <summary>Forget every password saved for the install at root; returns how many.</summary>
    internal static int RemoveAll(string root) => ForEach(PrefixFor(root), (_, account) =>
    {
        if (!CredDeleteW(PrefixFor(root) + account, Generic, 0) && Marshal.GetLastWin32Error() is int error and not NotFound)
        {
            throw new System.IO.IOException($"Windows did not remove a saved password: {new Win32Exception(error).Message}");
        }
    });

    private static int ForEach(string prefix, Action<IntPtr, string> visit)
    {
        if (!CredEnumerateW(prefix + "*", 0, out int count, out IntPtr list))
        {
            int error = Marshal.GetLastWin32Error();
            return error == NotFound ? 0
                : throw new System.IO.IOException($"Windows did not list the saved passwords: {new Win32Exception(error).Message}");
        }
        try
        {
            int visited = 0;
            for (int index = 0; index < count; index++)
            {
                IntPtr pointer = Marshal.ReadIntPtr(list, index * IntPtr.Size);
                Credential credential = Marshal.PtrToStructure<Credential>(pointer);
                string account = Marshal.PtrToStringUni(credential.TargetName)![prefix.Length..];
                // The first default folder's prefix also starts every other folder's names.
                if (credential.Type == Generic && !account.Contains('/'))
                {
                    visit(pointer, account);
                    visited++;
                }
            }
            return visited;
        }
        finally
        {
            CredFree(list);
        }
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Credential
    {
        public uint Flags;
        public uint Type;
        public IntPtr TargetName;
        public IntPtr Comment;
        public long LastWritten;
        public uint BlobSize;
        public IntPtr Blob;
        public uint Persist;
        public uint AttributeCount;
        public IntPtr Attributes;
        public IntPtr TargetAlias;
        public IntPtr UserName;
    }

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredEnumerateW(string filter, uint flags, out int count, out IntPtr credentials);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredWriteW(ref Credential credential, uint flags);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredDeleteW(string target, uint type, uint flags);

    [DllImport("advapi32.dll")]
    private static extern void CredFree(IntPtr buffer);
}
