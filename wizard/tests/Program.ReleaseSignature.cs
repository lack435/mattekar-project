using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static Task ManagedReleaseSignatureChecksKnownVector()
    {
        // RFC 6979 Appendix A.2.5, P-256 and SHA-256 for "sample".
        byte[] keyDer = Convert.FromHexString(
            "3059301306072A8648CE3D020106082A8648CE3D03010703420004" +
            "60FED4BA255A9D31C961EB74C6356D68C049B8923B61FA6CE669622E60F29FB6" +
            "7903FE1008B8BC99A41AE9E95628BC64F2F1B20C2D7E9F5177A3C294D4462299");
        byte[] signature = Convert.FromHexString(
            "3046022100EFD48B2AACB6A8FD1140DD9CD45E81D69D2C877B56AAF991C34D0EA84EAF3716" +
            "022100F7CB1C942D657C41D436C7A1B6E29F65F3E900DBB9AFF4064DC4AB2F843ACDA8");
        ECParameters key = ReleaseSignature.ReadPublicKey(keyDer);
        byte[] data = "sample"u8.ToArray();
        static bool PlatformReturnedFalse(ECParameters key, byte[] hash, byte[] signature) => false;

        ReleaseSignature.RequireValid(key, data, signature, PlatformReturnedFalse);
        Throws<InvalidDataException>(() =>
            ReleaseSignature.RequireValid(key, "Sample"u8.ToArray(), signature, PlatformReturnedFalse));
        Throws<InvalidDataException>(() =>
            ReleaseSignature.RequireValid(ReleaseSignature.ReadPublicKey(FixtureKey()), data, signature,
                                          PlatformReturnedFalse));

        byte[][] invalidSignatures =
        [
            signature[..^1],
            Convert.FromHexString("3006020100020101"), // r = 0
            Convert.FromHexString("30060201FF020101"), // r = -1
            Convert.FromHexString("300702020001020101"), // unnecessary leading zero
            Convert.FromHexString(
                "3026022100FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551020101"), // r = n
            Convert.FromHexString("300602010102010100"), // trailing byte
        ];
        foreach (byte[] invalid in invalidSignatures)
        {
            Throws<InvalidDataException>(() => ReleaseSignature.RequireValid(key, data, invalid,
                static (_, _, _) => throw new InvalidOperationException("invalid DER reached platform crypto")));
        }
        return Task.CompletedTask;
    }

    private static Task ChannelSignatureFallsBackAfterCryptoFailure()
    {
        byte[] channel = FixtureFile("channels/stable.json");
        byte[] key = FixtureKey();
        static bool CannotLoadKey(ECParameters key, byte[] hash, byte[] signature) =>
            throw new CryptographicException("injected P-256 key import failure");

        ChannelPointer pointer = PlayerRelease.VerifyChannel(channel, key, "stable", CannotLoadKey);
        Equal("2026.09.26.1", pointer.Version, "managed verification returned the signed pointer");
        byte[] edited = Encoding.ASCII.GetBytes(
            Encoding.ASCII.GetString(channel).Replace("2026.09.26.1", "2026.09.26.2"));
        InvalidDataException rejected = Throws<InvalidDataException>(() =>
            PlayerRelease.VerifyChannel(edited, key, "stable", CannotLoadKey));
        Contains("signature does not verify", rejected.Message, "managed verification rejected the edited pointer");
        Contains("platform's crypto could not load", rejected.Message, "provider failure was reported separately");

        Contains("public key is malformed", Throws<InvalidDataException>(() =>
            PlayerRelease.VerifyChannel(channel, [.. key, 0], "stable", CannotLoadKey)).Message, "trailing DER");
        byte[] offCurve = key.ToArray();
        Array.Clear(offCurve, offCurve.Length - 64, 64);
        Contains("public key is malformed", Throws<InvalidDataException>(() =>
            PlayerRelease.VerifyChannel(channel, offCurve, "stable", CannotLoadKey)).Message, "off-curve point");

        using ECDsa otherCurve = ECDsa.Create(ECCurve.NamedCurves.nistP384);
        byte[] otherKey = otherCurve.ExportSubjectPublicKeyInfo();
        JsonNode wrongCurveChannel = JsonNode.Parse(channel)!;
        wrongCurveChannel["key_id"] = PlayerRelease.KeyId(otherKey);
        Contains("not a P-256 key", Throws<InvalidDataException>(() =>
            PlayerRelease.VerifyChannel(Encoding.ASCII.GetBytes(wrongCurveChannel.ToJsonString()),
                                        otherKey, "stable", CannotLoadKey)).Message, "wrong curve");
        return Task.CompletedTask;
    }
}
