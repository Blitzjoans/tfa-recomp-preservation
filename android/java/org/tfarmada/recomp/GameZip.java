package org.tfarmada.recomp;

import java.io.EOFException;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.zip.CRC32;
import java.util.zip.DataFormatException;
import java.util.zip.Inflater;

/**
 * The game's folder out of a .zip the player picked: whatever folder of the zip holds the disc's executable, all of it, into
 * the app's own "game" folder. Read by its directory (a picked file is only a descriptor, which java.util.zip.ZipFile cannot
 * open), so a zip with much more in it - the PC's, the Steam Deck's - costs nothing for the rest.
 *
 * Each file is written beside its place, checked (CRC) and only then given its name, and the executable goes last: a copy cut
 * short goes on from there the next time, and the app never takes half a game for a whole one. Nothing of Android's is used
 * here, to be run on a PC too.
 */
final class GameZip {
    /** Something to tell the player as it is. */
    static final class Problem extends IOException {
        Problem(String text) {
            super(text);
        }
    }

    /** The player stopped it. */
    static final class Stopped extends IOException {
    }

    interface Progress {
        /** Bytes written of all there is to write; false: stop. */
        boolean at(long done, long total);
    }

    private static final class Entry {
        String name;
        File to;
        int method;
        boolean locked;
        long crc;
        long packed;
        long size;
        long header;
    }

    private static final int BLOCK = 256 * 1024;
    private static final String DAMAGED = Words.in("The zip is damaged or incomplete. Download it or copy it again.");

    private final FileChannel mIn;
    private final String mElf;
    private final byte[] mPacked = new byte[BLOCK];
    private final byte[] mPlain = new byte[BLOCK];

    GameZip(FileChannel in, String elf) {
        mIn = in;
        mElf = elf;
    }

    void extract(File game, Progress progress) throws IOException {
        List<Entry> all = directory();
        String root = null;
        for (Entry e : all) {
            int slash = e.name.lastIndexOf('/') + 1;
            if (e.name.substring(slash).equalsIgnoreCase(mElf) && (root == null || slash < root.length())) {
                root = e.name.substring(0, slash);
            }
        }
        if (root == null) {
            throw new Problem(Words.in("The game is not in that zip. Missing file:") + " " + mElf);
        }

        List<Entry> todo = new ArrayList<>();
        Entry elf = null;
        boolean data = false;
        long total = 0;
        for (Entry e : all) {
            if (!e.name.startsWith(root) || e.name.length() == root.length()) {
                continue;
            }
            String name = e.name.substring(root.length());
            for (String part : name.split("/")) {
                if (part.isEmpty() || part.equals(".") || part.equals("..") || part.indexOf(':') >= 0) {
                    throw new Problem(Words.in("The zip has a file name that is not accepted:") + " " + name);
                }
            }
            e.to = new File(game, name);
            if (e.name.endsWith("/")) {
                make(e.to);
                continue;
            }
            data |= name.equalsIgnoreCase("TFA.ZIP");
            if (name.equalsIgnoreCase(mElf)) {
                elf = e;
                continue;
            }
            // (there from an earlier try; a memory card's file is never replaced: the phone's saved games are the player's)
            String lower = name.toLowerCase(Locale.ROOT);
            boolean card = lower.startsWith("mc0/") || lower.startsWith("mc1/");
            if (e.to.isFile() && (card || e.to.length() == e.size)) {
                continue;
            }
            todo.add(e);
            total += e.size;
        }
        if (!data) {
            throw new Problem(Words.in("The game is not in that zip. Missing file:") + " TFA.ZIP");
        }
        todo.add(elf);
        total += elf.size;
        for (Entry e : todo) {
            if (e.locked) {
                throw new Problem(Words.in("That zip has a password. One without it is needed."));
            }
            if (e.method != 0 && e.method != 8) {
                throw new Problem(Words.in("That zip uses a compression that is not accepted. Make it as an ordinary zip. Method:") + " " + e.method);
            }
        }

        make(game);
        long free = game.getUsableSpace();
        if (free < total + (64L << 20)) {
            throw new Problem(String.format(Locale.getDefault(), Words.in("There is no room on the phone: %1$.1f GB are needed and %2$.1f GB are free."),
                (total + (64L << 20)) / 1e9, free / 1e9));
        }
        long done = 0;
        for (Entry e : todo) {
            write(e, done, total, progress);
            done += e.size;
        }
    }

    private void write(Entry e, long before, long total, Progress progress) throws IOException {
        make(e.to.getParentFile());
        File part = new File(e.to.getPath() + ".part");
        boolean good = false;
        Inflater inflater = e.method == 8 ? new Inflater(true) : null;
        try (FileOutputStream out = new FileOutputStream(part)) {
            ByteBuffer h = read(e.header, 30);
            if (h.getInt(0) != 0x04034b50) {
                throw new Problem(DAMAGED);
            }
            long at = e.header + 30 + (h.getShort(26) & 0xFFFF) + (h.getShort(28) & 0xFFFF);
            long left = e.packed;
            long written = 0;
            boolean padded = false;
            CRC32 crc = new CRC32();
            while (written < e.size) {
                int n;
                if (inflater == null) {
                    n = (int) Math.min(BLOCK, left);
                    if (n == 0) {
                        throw new Problem(DAMAGED);
                    }
                    fill(mPlain, n, at);
                    at += n;
                    left -= n;
                } else {
                    if (inflater.needsInput()) {
                        int k = (int) Math.min(BLOCK, left);
                        if (k > 0) {
                            fill(mPacked, k, at);
                            at += k;
                            left -= k;
                        } else if (!padded) {
                            mPacked[0] = 0; // (a byte more than there is: what zlib asks of data without its header)
                            k = 1;
                            padded = true;
                        } else {
                            throw new Problem(DAMAGED);
                        }
                        inflater.setInput(mPacked, 0, k);
                    }
                    n = inflater.inflate(mPlain);
                    if (n == 0 && (inflater.finished() || inflater.needsDictionary())) {
                        throw new Problem(DAMAGED);
                    }
                }
                if (written + n > e.size) {
                    throw new Problem(DAMAGED);
                }
                crc.update(mPlain, 0, n);
                out.write(mPlain, 0, n);
                written += n;
                if (!progress.at(before + written, total)) {
                    throw new Stopped();
                }
            }
            if (crc.getValue() != e.crc) {
                throw new Problem(DAMAGED);
            }
            good = true;
        } catch (DataFormatException | EOFException x) {
            throw new Problem(DAMAGED);
        } finally {
            if (inflater != null) {
                inflater.end();
            }
            if (!good) {
                part.delete();
            }
        }
        if (e.to.exists() && !e.to.delete() || !part.renameTo(e.to)) {
            part.delete();
            throw new IOException(Words.in("Cannot be written:") + " " + e.to.getName());
        }
    }

    // ---- the zip's directory, at its end ----
    private List<Entry> directory() throws IOException {
        long length = mIn.size();
        int tail = (int) Math.min(length, 22 + 65535);
        ByteBuffer b = tail < 22 ? null : read(length - tail, tail);
        int end = tail - 22;
        while (end >= 0 && !(b.getInt(end) == 0x06054b50 && end + 22 + (b.getShort(end + 20) & 0xFFFF) <= tail)) {
            --end;
        }
        if (end < 0) {
            boolean zip = length >= 4 && read(0, 4).getInt(0) == 0x04034b50;
            throw new Problem(zip ? DAMAGED : Words.in("That file is not a zip."));
        }
        long count = b.getShort(end + 10) & 0xFFFF;
        long size = b.getInt(end + 12) & 0xFFFFFFFFL;
        long at = b.getInt(end + 16) & 0xFFFFFFFFL;
        if ((count == 0xFFFF || size == 0xFFFFFFFFL || at == 0xFFFFFFFFL) && length - tail + end >= 20) {
            ByteBuffer locator = read(length - tail + end - 20, 20);
            if (locator.getInt(0) == 0x07064b50) {
                ByteBuffer z = read(locator.getLong(8), 56);
                if (z.getInt(0) != 0x06064b50) {
                    throw new Problem(DAMAGED);
                }
                count = z.getLong(32);
                size = z.getLong(40);
                at = z.getLong(48);
            }
        }
        if (size < 0 || size > (256L << 20) || at < 0 || at + size > length) {
            throw new Problem(DAMAGED);
        }
        ByteBuffer d = read(at, (int) size);
        List<Entry> all = new ArrayList<>();
        int p = 0;
        for (long i = 0; i < count; ++i) {
            if (p + 46 > size || d.getInt(p) != 0x02014b50) {
                throw new Problem(DAMAGED);
            }
            Entry e = new Entry();
            e.locked = (d.getShort(p + 8) & 1) != 0;
            e.method = d.getShort(p + 10) & 0xFFFF;
            e.crc = d.getInt(p + 16) & 0xFFFFFFFFL;
            e.packed = d.getInt(p + 20) & 0xFFFFFFFFL;
            e.size = d.getInt(p + 24) & 0xFFFFFFFFL;
            e.header = d.getInt(p + 42) & 0xFFFFFFFFL;
            int name = d.getShort(p + 28) & 0xFFFF;
            int extra = d.getShort(p + 30) & 0xFFFF;
            int comment = d.getShort(p + 32) & 0xFFFF;
            int x = p + 46 + name;
            int next = x + extra + comment;
            if (next > size) {
                throw new Problem(DAMAGED);
            }
            e.name = new String(d.array(), p + 46, name, StandardCharsets.UTF_8).replace('\\', '/');
            for (int stop = x + extra; x + 4 <= stop;) {
                int id = d.getShort(x) & 0xFFFF;
                int q = x + 4;
                x = q + (d.getShort(x + 2) & 0xFFFF);
                if (id != 1 || x > stop) {
                    continue;
                }
                if (e.size == 0xFFFFFFFFL && q + 8 <= x) {
                    e.size = d.getLong(q);
                    q += 8;
                }
                if (e.packed == 0xFFFFFFFFL && q + 8 <= x) {
                    e.packed = d.getLong(q);
                    q += 8;
                }
                if (e.header == 0xFFFFFFFFL && q + 8 <= x) {
                    e.header = d.getLong(q);
                }
            }
            if (e.size < 0 || e.packed < 0 || e.header < 0) {
                throw new Problem(DAMAGED);
            }
            all.add(e);
            p = next;
        }
        return all;
    }

    private ByteBuffer read(long at, int n) throws IOException {
        byte[] to = new byte[n];
        try {
            fill(to, n, at);
        } catch (EOFException | IllegalArgumentException x) {
            throw new Problem(DAMAGED);
        }
        return ByteBuffer.wrap(to).order(ByteOrder.LITTLE_ENDIAN);
    }

    private void fill(byte[] to, int n, long at) throws IOException {
        ByteBuffer b = ByteBuffer.wrap(to, 0, n);
        while (b.hasRemaining()) {
            int k = mIn.read(b, at);
            if (k <= 0) {
                throw new EOFException();
            }
            at += k;
        }
    }

    private static void make(File folder) throws IOException {
        if (!folder.isDirectory() && !folder.mkdirs() && !folder.isDirectory()) {
            throw new IOException(Words.in("Cannot make the folder:") + " " + folder.getName());
        }
    }
}
