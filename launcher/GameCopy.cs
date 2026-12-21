using System;
using System.IO;
using System.Security.Cryptography;
using System.Text;

// Only the three verified PE32 images below have a known renderer ABI.
sealed class Profile
{
    public readonly string Label, Folder, Executable, SourceHash, OutputHash;
    public readonly bool Gold;

    Profile(string label, string executable, string source, string output, bool gold = false)
    {
        Label = label;
        Executable = executable;
        SourceHash = source;
        OutputHash = output;
        Gold = gold;
        Folder = gold ? "The Nations Gold" : "Alien Nations 2 PL";
    }

    public static readonly Profile[] Supported = {
        new Profile("Alien Nations 2 PL 1.0.0.25", "AN2PL.exe",
            "3797c5e59f24f2c264c391d7af048bfac7abd26f18399cc86d11b8cfce2544b6",
            "491ede881a7d62abf78cd9111b63b755b4d21fbc5d9dac3776203b8623e70727"),
        new Profile("Alien Nations 2 PL 1.0.0.25 (1080p)", "AN2PL1080.exe",
            "a89cb0c58e82ebb24d9c484fd2e54f8367e5c1b355beaf8105c696fb71992d68",
            "8f73b004f8822078afe27e38406b9f8da0e0e9d4a0054faa55bba48dbe43c4e8"),
        new Profile("The Nations Gold 2.0.0.28", "AN2Gold.exe",
            "472ee66354a8a17b9366484d5b7c30aee435eed5df3caebd09ab56af4f86d7e9",
            "9c3c1f21b0e5f2bca14eb9fbf6b8a55d11dcb4a1d967a60215cef5e9b3b43c00", true)
    };

    static string Hash(Stream stream)
    {
        stream.Position = 0;
        using (var sha = SHA256.Create())
            return BitConverter.ToString(sha.ComputeHash(stream)).Replace("-", "").ToLowerInvariant();
    }

    public static Profile Identify(string path)
    {
        using (var file = File.OpenRead(path)) {
            string digest = Hash(file);
            return Array.Find(Supported, p => p.SourceHash == digest);
        }
    }

    public void PrepareCopy(string source, string target, bool checkOnly)
    {
        if (File.Exists(target))
        {
            if (Identify(source) != this) throw new InvalidDataException("Zmieniono plik Game.exe.");
            using (var file = File.OpenRead(target))
                if (Hash(file) != OutputHash)
                    throw new InvalidDataException("Niezgodna kopia gry. Plik pozostawiono bez zmian.\n" + target);
            return;
        }

        // Verify both sides before creating any file. The original is opened read-only.
        byte[] image = File.ReadAllBytes(source);
        using (var memory = new MemoryStream(image))
        using (var writer = new BinaryWriter(memory))
        {
            if (Hash(memory) != SourceHash) throw new InvalidDataException("Nieobsługiwana wersja Game.exe.");
            AddDisplayDriver(image, writer);
            if (Hash(memory) != OutputHash) throw new InvalidDataException("Błąd weryfikacji kopii gry.");
        }
        if (!checkOnly)
            using (var file = new FileStream(target, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                file.Write(image, 0, image.Length);
    }

    void AddDisplayDriver(byte[] image, BinaryWriter writer)
    {
        // Preserve the ten original import descriptors and the existing IAT.
        // Gold has a separate thunk in .idata. PL extends its contiguous IAT.
        const int descriptors = 10 * 20;
        const int directorySize = descriptors + 2 * 20;
        int directory = Gold ? 0xa878a0 : 0x73c160;
        int offset = Gold ? 0xa074a0 : 0x73c160;
        int thunk = Gold ? 0xa879c0 : 0x73a388;
        int names = directory + directorySize;
        int symbol = names + 8;
        var stream = writer.BaseStream;
        stream.Position = Gold ? 0x100 : 0x170;
        writer.Write(directory);
        writer.Write(directorySize);
        if (Gold) {
            stream.Position = 0x2b8 + 16; // .idata SizeOfRawData
            writer.Write(0x1a00);
        } else {
            stream.Position = 0x210 + 8; // .rdata VirtualSize
            writer.Write(0x2276);
            stream.Position = 0x1cc;
            writer.Write(0x390);
        }
        byte[] entry = Encoding.ASCII.GetBytes("AN2StartGame\0");
        stream.Position = offset;
        writer.Write(image, Gold ? 0xa05c00 : 0x73ac5c, descriptors);
        writer.Write(names);
        writer.Write(0L);
        writer.Write(symbol + 2 + entry.Length);
        writer.Write(thunk);
        writer.Write(new byte[20]);
        writer.Write(symbol);
        writer.Write(0);
        writer.Write((ushort)0);
        writer.Write(entry);
        writer.Write(Encoding.ASCII.GetBytes("AN2Display.dll\0"));
        stream.Position = Gold ? 0xa075c0 : 0x73a388;
        writer.Write(symbol);
        writer.Write(0);

        // Route only the display factory calls to AN2StartGame(HWND, dimensions).
        int[] calls = Gold ? new[] { 0x7a2c68, 0x7a2c87, 0x7a152e } : new[] { 0x68828f, 0x6882ba };
        foreach (int call in calls)
        {
            stream.Position = call;
            if (Gold) writer.Write(new byte[] { 0x83, 0xc4, 0xf8 }); // Original argument space
            writer.Write(new byte[] { 0x8b, 0x4d, 0x90, 0xba });
            writer.Write(Gold ? 0xcdfd20 : 0xbb7a00);
            writer.Write((ushort)0x15ff);
            writer.Write(0x400000 + thunk);
            writer.Write((byte)0x90);
        }
    }
}
