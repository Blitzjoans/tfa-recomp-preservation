package org.tfarmada.recomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.graphics.pdf.PdfRenderer;
import android.media.AudioFormat;
import android.media.Image;
import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.util.Log;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.UnknownHostException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Locale;

/**
 * The setup screen's work that needs Android's own (transformers/src/setup_screen.h is the screen, android/setup_android.cpp
 * calls these from its thread): a picked file opened, the Steam Deck's zip unpacked, a PDF's pages made into pictures, a film
 * decoded with the phone's codecs, a new version downloaded. Each returns "" or what went wrong.
 */
final class SetupFiles {
    private static final String TAG = "TransformersArmada";
    private static final int PAGE_HEIGHT = 2200;
    private static final long WAIT = 10_000; // (microseconds)

    /** How far it is, of how much (0: not known); false: stop. (setup_android.cpp) */
    private static native boolean told(long done, long total);
    /** The film's file begun; the sound, all of it, then the pictures in order; its end. Each "" or a problem. */
    private static native String filmBegin(String file, int soundRate);
    private static native void filmSound(ByteBuffer pairs, int count);
    private static native String filmPicture(ByteBuffer y, int yStride, ByteBuffer u, ByteBuffer v, int uvStride, int uvStep, int at, int uvAt,
        int width, int height, double shape, boolean matrix709, double seconds);
    private static native String filmEnd(double lastLength, boolean whole);

    private SetupFiles() {
    }

    private static final class Stopped extends IOException {
    }

    private static String problem(String what, Exception x) {
        Log.e(TAG, what, x);
        return x.getMessage() != null ? x.getMessage() : x.toString();
    }

    /** The file: what the phone's picker gave, or a path (one found in Downloads, or written out of a .zip). */
    private static ParcelFileDescriptor descriptor(Context c, String address) throws IOException {
        return address.startsWith("/") ? ParcelFileDescriptor.open(new File(address), ParcelFileDescriptor.MODE_READ_ONLY)
            : c.getContentResolver().openFileDescriptor(Uri.parse(address), "r");
    }

    /** A descriptor of the file, the caller's to close; -1: it cannot be read. */
    static int open(Context c, String address) {
        try {
            ParcelFileDescriptor fd = descriptor(c, address);
            return fd == null ? -1 : fd.detachFd();
        } catch (Exception x) {
            Log.e(TAG, "the file", x);
            return -1;
        }
    }

    // ---- the web, for the new versions ----
    private static HttpURLConnection ask(String address) throws IOException {
        HttpURLConnection web = (HttpURLConnection) new URL(address).openConnection();
        web.setConnectTimeout(15_000);
        web.setReadTimeout(30_000);
        web.setRequestProperty("User-Agent", "transformers-armada-setup");
        web.setRequestProperty("Accept-Encoding", "identity"); // (or its length would not be the file's)
        return web;
    }

    /** An address asked, not followed on: the answer's status, where it sends on to and what was wrong, a line each. */
    static String get(String address, String accept) {
        HttpURLConnection web = null;
        try {
            web = ask(address);
            web.setInstanceFollowRedirects(false);
            web.setRequestProperty("Accept", accept);
            int status = web.getResponseCode();
            String on = web.getHeaderField("Location");
            return status + "\n" + (on == null ? "" : on) + "\n";
        } catch (Exception x) {
            return "0\n\n" + (x instanceof UnknownHostException ? "no internet connection" : problem("the web", x)).replace('\n', ' ');
        } finally {
            if (web != null) {
                web.disconnect();
            }
        }
    }

    /** A file of the web's, whole or not at all. */
    static String download(String address, String file) {
        File part = new File(file + ".part");
        HttpURLConnection web = null;
        try {
            web = ask(address);
            if (web.getResponseCode() != HttpURLConnection.HTTP_OK) {
                throw new IOException("status " + web.getResponseCode());
            }
            long total = Math.max(0, web.getContentLengthLong()), done = 0;
            try (InputStream in = web.getInputStream(); FileOutputStream out = new FileOutputStream(part)) {
                byte[] block = new byte[1 << 16];
                for (int n; (n = in.read(block)) >= 0; done += n) {
                    if (!told(done, total)) {
                        throw new Stopped();
                    }
                    out.write(block, 0, n);
                }
            }
            if (done == 0 || (total > 0 && done != total) || !part.renameTo(new File(file))) {
                throw new IOException(done + " of " + total + " bytes");
            }
            told(done, done);
            return "";
        } catch (Stopped x) {
            part.delete();
            return "Stopped.";
        } catch (Exception x) {
            part.delete();
            return problem("the download", x);
        } finally {
            if (web != null) {
                web.disconnect();
            }
        }
    }

    static String zip(Context c, String address, String folder) {
        try (ParcelFileDescriptor fd = descriptor(c, address);
             FileInputStream in = new FileInputStream(fd.getFileDescriptor())) {
            new GameZip(in.getChannel(), c.getString(R.string.elf_name)).extract(new File(folder), SetupFiles::told);
            return "";
        } catch (GameZip.Stopped x) {
            return "Stopped.";
        } catch (Exception x) {
            return problem("the zip", x);
        }
    }

    static String manual(Context c, String address, String folder) {
        try (ParcelFileDescriptor fd = descriptor(c, address);
             PdfRenderer pdf = new PdfRenderer(fd)) {
            int pages = pdf.getPageCount();
            for (int i = 0; i < pages; ++i) {
                if (!told(i, pages)) {
                    throw new Stopped();
                }
                try (PdfRenderer.Page page = pdf.openPage(i);
                     FileOutputStream out = new FileOutputStream(new File(folder, String.format(Locale.ROOT, "%02d.jpg", i + 1)))) {
                    int width = Math.max(1, Math.round((float) PAGE_HEIGHT * page.getWidth() / page.getHeight()));
                    Bitmap picture = Bitmap.createBitmap(width, PAGE_HEIGHT, Bitmap.Config.ARGB_8888);
                    picture.eraseColor(Color.WHITE);
                    page.render(picture, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
                    boolean written = picture.compress(Bitmap.CompressFormat.JPEG, 88, out);
                    picture.recycle();
                    if (!written) {
                        return "The game's folder cannot be written to: is there room left?";
                    }
                }
            }
            return "";
        } catch (Stopped x) {
            return "Stopped.";
        } catch (Exception x) {
            return problem("the manual", x);
        }
    }

    /** Any film the phone plays, made into the game's own format (tools/film_to_pss/film_encoder.h). */
    static String film(Context c, String address, String file) {
        boolean begun = false;
        try (ParcelFileDescriptor fd = descriptor(c, address)) {
            MediaExtractor sound = open(fd, "audio/"), picture = open(fd, "video/");
            try {
                if (picture == null) {
                    return "This phone cannot read that film.";
                }
                MediaFormat as = sound == null ? null : sound.getTrackFormat(sound.getSampleTrackIndex());
                String p = filmBegin(file, as == null ? 48000 : as.getInteger(MediaFormat.KEY_SAMPLE_RATE));
                if (!p.isEmpty()) {
                    return p;
                }
                begun = true;
                if (sound != null) {
                    sound(sound, as);
                }
                double last = pictures(picture);
                begun = false;
                return filmEnd(last, true);
            } finally {
                if (sound != null) {
                    sound.release();
                }
                if (picture != null) {
                    picture.release();
                }
            }
        } catch (Stopped x) {
            return "Stopped.";
        } catch (Exception x) {
            return problem("the film", x);
        } finally {
            if (begun) {
                filmEnd(0, false);
            }
        }
    }

    /** The film's first track of a kind, chosen; null: none. */
    private static MediaExtractor open(ParcelFileDescriptor fd, String kind) throws IOException {
        MediaExtractor e = new MediaExtractor();
        e.setDataSource(fd.getFileDescriptor());
        for (int i = 0; i < e.getTrackCount(); ++i) {
            String mime = e.getTrackFormat(i).getString(MediaFormat.KEY_MIME);
            if (mime != null && mime.startsWith(kind)) {
                e.selectTrack(i);
                return e;
            }
        }
        e.release();
        return null;
    }

    private static boolean feed(MediaCodec codec, MediaExtractor from) {
        int in = codec.dequeueInputBuffer(WAIT);
        if (in < 0) {
            return false;
        }
        int n = from.readSampleData(codec.getInputBuffer(in), 0);
        if (n < 0) {
            codec.queueInputBuffer(in, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
            return true;
        }
        codec.queueInputBuffer(in, 0, n, from.getSampleTime(), 0);
        from.advance();
        return false;
    }

    private static void sound(MediaExtractor from, MediaFormat format) throws IOException {
        MediaCodec codec = MediaCodec.createDecoderByType(format.getString(MediaFormat.KEY_MIME));
        try {
            codec.configure(format, null, null, 0);
            codec.start();
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            int channels = format.getInteger(MediaFormat.KEY_CHANNEL_COUNT), rate = format.getInteger(MediaFormat.KEY_SAMPLE_RATE);
            boolean floats = false, given = false, first = true;
            ByteBuffer pairs = null;
            while (true) {
                if (!told(0, 0)) {
                    throw new Stopped();
                }
                given = given || feed(codec, from);
                int out = codec.dequeueOutputBuffer(info, WAIT);
                if (out == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat now = codec.getOutputFormat();
                    channels = now.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                    floats = now.containsKey(MediaFormat.KEY_PCM_ENCODING) && now.getInteger(MediaFormat.KEY_PCM_ENCODING) == AudioFormat.ENCODING_PCM_FLOAT;
                }
                if (out < 0) {
                    continue;
                }
                ByteBuffer data = codec.getOutputBuffer(out).order(ByteOrder.nativeOrder());
                data.position(info.offset).limit(info.offset + info.size);
                int count = info.size / (channels * (floats ? 4 : 2));
                // (a sound that begins later than the pictures: silence until then)
                int before = first && count > 0 ? (int) Math.max(0, info.presentationTimeUs * rate / 1_000_000) : 0;
                if (count > 0) {
                    first = false;
                    if (pairs == null || pairs.capacity() < (count + before) * 8) {
                        pairs = ByteBuffer.allocateDirect((count + before) * 8).order(ByteOrder.nativeOrder());
                    }
                    pairs.clear();
                    for (int i = 0; i < before * 2; ++i) {
                        pairs.putFloat(0.0f);
                    }
                    float[] s = new float[channels];
                    for (int i = 0; i < count; ++i) {
                        for (int k = 0; k < channels; ++k) {
                            s[k] = floats ? data.getFloat() : data.getShort() / 32768.0f;
                        }
                        float l = s[0], r = channels > 1 ? s[1] : s[0];
                        if (channels >= 6) { // (left, right, centre, bass, left behind, right behind)
                            l = (l + 0.7071f * s[2] + 0.7071f * s[4]) / 2.0f;
                            r = (r + 0.7071f * s[2] + 0.7071f * s[5]) / 2.0f;
                        }
                        pairs.putFloat(l).putFloat(r);
                    }
                    filmSound(pairs, count + before);
                }
                codec.releaseOutputBuffer(out, false);
                if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                    return;
                }
            }
        } finally {
            codec.release();
        }
    }

    /** All of the film's pictures; how long the last one stays, in seconds. */
    private static double pictures(MediaExtractor from) throws IOException {
        MediaFormat format = from.getTrackFormat(from.getSampleTrackIndex());
        long length = format.containsKey(MediaFormat.KEY_DURATION) ? format.getLong(MediaFormat.KEY_DURATION) : 0;
        format.setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatYUV420Flexible);
        MediaCodec codec = MediaCodec.createDecoderByType(format.getString(MediaFormat.KEY_MIME));
        try {
            codec.configure(format, null, null, 0);
            codec.start();
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            boolean given = false;
            double at = 0, step = 1.0 / 30.0, squeeze = 1.0;
            boolean matrix709 = false, known = false;
            while (true) {
                given = given || feed(codec, from);
                int out = codec.dequeueOutputBuffer(info, WAIT);
                if (out == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat now = codec.getOutputFormat();
                    if (now.containsKey(MediaFormat.KEY_PIXEL_ASPECT_RATIO_WIDTH) && now.containsKey(MediaFormat.KEY_PIXEL_ASPECT_RATIO_HEIGHT)) {
                        squeeze = (double) now.getInteger(MediaFormat.KEY_PIXEL_ASPECT_RATIO_WIDTH) / Math.max(1, now.getInteger(MediaFormat.KEY_PIXEL_ASPECT_RATIO_HEIGHT));
                    }
                    if (now.containsKey(MediaFormat.KEY_COLOR_STANDARD)) {
                        matrix709 = now.getInteger(MediaFormat.KEY_COLOR_STANDARD) == MediaFormat.COLOR_STANDARD_BT709;
                        known = true;
                    }
                }
                if (out < 0) {
                    continue;
                }
                if (info.size > 0) {
                    double when = info.presentationTimeUs / 1e6;
                    try (Image image = codec.getOutputImage(out)) {
                        if (image == null || image.getFormat() != ImageFormat.YUV_420_888) {
                            throw new IOException("the pictures' format is not one that can be read (" + (image == null ? "none" : image.getFormat()) + ")");
                        }
                        Rect r = image.getCropRect();
                        Image.Plane[] p = image.getPlanes();
                        int yAt = r.top * p[0].getRowStride() + r.left * p[0].getPixelStride();
                        int uvAt = r.top / 2 * p[1].getRowStride() + r.left / 2 * p[1].getPixelStride();
                        String problem = filmPicture(p[0].getBuffer(), p[0].getRowStride(), p[1].getBuffer(), p[2].getBuffer(), p[1].getRowStride(), p[1].getPixelStride(),
                            yAt, uvAt, r.width(), r.height(), squeeze * r.width() / Math.max(1, r.height()), known ? matrix709 : r.height() >= 720, when);
                        if (!problem.isEmpty()) {
                            throw new IOException(problem);
                        }
                    }
                    if (when > at) {
                        step = Math.min(1.0, when - at);
                    }
                    at = when;
                    if (!told(info.presentationTimeUs / 1000, length / 1000)) {
                        throw new Stopped();
                    }
                }
                codec.releaseOutputBuffer(out, false);
                if ((info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0) {
                    return step;
                }
            }
        } finally {
            codec.release();
        }
    }
}
