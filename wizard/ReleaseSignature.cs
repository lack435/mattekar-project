using System.Formats.Asn1;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;

namespace ACSetupWizard;

/// <summary>Release signatures use only P-256 with SHA-256 and DER encoding.</summary>
internal static class ReleaseSignature
{
    private const string EcPublicKeyOid = "1.2.840.10045.2.1";
    private const string P256Oid = "1.2.840.10045.3.1.7";
    private const int CoordinateSize = 32;

    // NIST SP 800-186 section 3.2.1.3. P-256 has a = -3 and cofactor 1.
    private static readonly BigInteger Prime = UnsignedHex("FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF");
    private static readonly BigInteger Order = UnsignedHex("FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551");
    private static readonly BigInteger CurveB = UnsignedHex("5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B");
    private static readonly Point Generator = new(
        UnsignedHex("6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296"),
        UnsignedHex("4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5"));
    private readonly record struct Point(BigInteger X, BigInteger Y);

    internal static ECParameters ReadPublicKey(byte[] der)
    {
        const string malformed = "the release public key is malformed";
        try
        {
            AsnReader reader = new(der, AsnEncodingRules.DER);
            AsnReader spki = reader.ReadSequence();
            AsnReader algorithm = spki.ReadSequence();
            if (algorithm.ReadObjectIdentifier() != EcPublicKeyOid)
            {
                throw new InvalidDataException("the release public key is not an EC key");
            }
            if (algorithm.ReadObjectIdentifier() != P256Oid)
            {
                throw new InvalidDataException("the release public key is not a P-256 key");
            }
            algorithm.ThrowIfNotEmpty();
            byte[] point = spki.ReadBitString(out int unusedBits);
            spki.ThrowIfNotEmpty();
            reader.ThrowIfNotEmpty();
            if (unusedBits != 0 || point.Length != 1 + 2 * CoordinateSize || point[0] != 0x04)
            {
                throw new InvalidDataException(malformed);
            }

            ECPoint coordinates = new() { X = point[1..(1 + CoordinateSize)], Y = point[(1 + CoordinateSize)..] };
            BigInteger x = Unsigned(coordinates.X);
            BigInteger y = Unsigned(coordinates.Y);
            if (x >= Prime || y >= Prime ||
                Mod(y * y - (x * x * x - 3 * x + CurveB), Prime) != BigInteger.Zero)
            {
                throw new InvalidDataException(malformed);
            }
            return new ECParameters { Curve = ECCurve.NamedCurves.nistP256, Q = coordinates };
        }
        catch (AsnContentException exception)
        {
            throw new InvalidDataException(malformed, exception);
        }
    }

    internal static byte[] Hash(byte[] bytes)
    {
        try
        {
            return SHA256.HashData(bytes);
        }
        catch (Exception exception) when (IsPlatformCryptoFailure(exception))
        {
            throw new InvalidDataException("this platform's crypto cannot compute SHA-256 for the release check", exception);
        }
    }

    internal static void RequireValid(ECParameters key, byte[] data, byte[] signature,
        Func<ECParameters, byte[], byte[], bool> verifyWithPlatform)
    {
        const string invalid = "the channel signature does not verify";
        if (!TryReadSignature(signature, out BigInteger r, out BigInteger s))
        {
            throw new InvalidDataException(invalid);
        }
        byte[] hash = Hash(data);
        Exception? platformFailure = null;
        try
        {
            if (verifyWithPlatform(key, hash, signature))
            {
                return;
            }
        }
        catch (Exception exception) when (IsPlatformCryptoFailure(exception))
        {
            platformFailure = exception;
        }

        // Windows .NET can also report a provider error as a false verification result.
        Point publicKey = new(Unsigned(key.Q.X), Unsigned(key.Q.Y));
        if (!VerifyManaged(publicKey, hash, r, s))
        {
            if (platformFailure is not null)
            {
                throw new InvalidDataException(invalid + ". This platform's crypto could not load the release key " +
                    "or verify the signature, and managed verification rejected the signature.", platformFailure);
            }
            throw new InvalidDataException(invalid);
        }
    }

    internal static bool VerifyWithPlatform(ECParameters key, byte[] hash, byte[] signature)
    {
        using ECDsa verifier = ECDsa.Create(key);
        return verifier.VerifyHash(hash, signature, DSASignatureFormat.Rfc3279DerSequence);
    }

    private static bool IsPlatformCryptoFailure(Exception exception) =>
        exception is CryptographicException or NotSupportedException or DllNotFoundException or EntryPointNotFoundException;

    private static bool TryReadSignature(byte[] der, out BigInteger r, out BigInteger s)
    {
        r = s = BigInteger.Zero;
        // SEQUENCE of two INTEGERs of at most 32 bytes plus a sign byte each.
        if (der.Length > 72)
        {
            return false;
        }
        try
        {
            AsnReader reader = new(der, AsnEncodingRules.DER);
            AsnReader signature = reader.ReadSequence();
            r = signature.ReadInteger();
            s = signature.ReadInteger();
            signature.ThrowIfNotEmpty();
            reader.ThrowIfNotEmpty();
            return r > 0 && r < Order && s > 0 && s < Order;
        }
        catch (AsnContentException)
        {
            return false;
        }
    }

    // FIPS 186-5 section 6.4.2. All operands are public, so variable-time arithmetic is fine.
    private static bool VerifyManaged(Point key, byte[] hash, BigInteger r, BigInteger s)
    {
        BigInteger inverse = Invert(s, Order);
        BigInteger u1 = Mod(Unsigned(hash) * inverse, Order);
        BigInteger u2 = Mod(r * inverse, Order);
        Point? result = Add(Multiply(Generator, u1), Multiply(key, u2));
        return result is Point point && Mod(point.X, Order) == r;
    }

    private static Point? Multiply(Point point, BigInteger scalar)
    {
        Point? result = null;
        Point? doubled = point;
        for (; scalar > 0; scalar >>= 1)
        {
            if (!scalar.IsEven)
            {
                result = Add(result, doubled);
            }
            doubled = Add(doubled, doubled);
        }
        return result;
    }

    // A null point represents the point at infinity.
    private static Point? Add(Point? left, Point? right)
    {
        if (left is not Point a)
        {
            return right;
        }
        if (right is not Point b)
        {
            return left;
        }
        BigInteger slope;
        if (a.X == b.X)
        {
            if (a.Y != b.Y || a.Y.IsZero)
            {
                return null;
            }
            slope = (3 * a.X * a.X - 3) * Invert(2 * a.Y, Prime);
        }
        else
        {
            slope = (b.Y - a.Y) * Invert(b.X - a.X, Prime);
        }
        slope = Mod(slope, Prime);
        BigInteger x = Mod(slope * slope - a.X - b.X, Prime);
        return new Point(x, Mod(slope * (a.X - x) - a.Y, Prime));
    }

    private static BigInteger Invert(BigInteger value, BigInteger prime) =>
        BigInteger.ModPow(Mod(value, prime), prime - 2, prime);

    private static BigInteger Mod(BigInteger value, BigInteger modulus)
    {
        BigInteger remainder = value % modulus;
        return remainder.Sign < 0 ? remainder + modulus : remainder;
    }

    private static BigInteger Unsigned(ReadOnlySpan<byte> bytes) =>
        new(bytes, isUnsigned: true, isBigEndian: true);

    private static BigInteger UnsignedHex(string hex) => Unsigned(Convert.FromHexString(hex));
}
