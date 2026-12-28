package org.tfarmada.recomp;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.pdf.PdfRenderer;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.os.OperationCanceledException;
import android.os.ParcelFileDescriptor;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Locale;

/**
 * What the icon opens. With the game's files there it goes straight to the game; without them it takes them out of a .zip the
 * player picks (GameZip). After a crash, or from the icon's own menu (@string/log), it offers the log to send: the app's folder
 * cannot be opened on the phone itself.
 */
public class StartActivity extends Activity {
    private static final String TAG = "TransformersArmada";
    private static final String SHOW = "org.tfarmada.recomp.SHOW";
    private static final int PICK = 1;
    private static final int PICK_FILM = 2;
    private static final int PICK_MANUAL = 3;

    private File mFiles;
    private String mElf;
    private TextView mText;
    private TextView mSmall;
    private ProgressBar mBar;
    private Button mFirst;
    private Button mSecond;
    private Button mThird;
    private Button mFourth;
    private String mGpu = "";
    private volatile boolean mImporting;
    private volatile boolean mStop;
    private CancellationSignal mOpening;

    /** What the phone's GPU has of what the renderer needs (gpu_check.cpp). */
    static native String gpu(String language);

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        mElf = getString(R.string.elf_name);
        mFiles = getExternalFilesDir(null);
        String failure = lastFailure();
        boolean asked = SHOW.equals(getIntent().getAction());
        if (ready() && failure == null && !asked) {
            play();
            return;
        }
        build();
        if (mFiles == null) {
            say(Words.in("The app's folder cannot be opened."));
        } else if (!ready()) {
            askForZip(null);
        } else {
            say(failure != null ? Words.in("Last time the game closed because of an error:") + "\n" + failure + "\n\n"
                    + Words.in("You can share the log to find out why.")
                : Words.in("The game is installed. From here you can share the log of the last game."));
            button(mFirst, Words.in("Play"), v -> play());
            button(mSecond, Words.in("Share the log"), v -> share());
            extras();
        }
        readGpu();
    }

    @Override
    protected void onDestroy() {
        stop();
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        if (mImporting) {
            moveTaskToBack(true); // (it goes on)
        } else {
            super.onBackPressed();
        }
    }

    private boolean ready() {
        return mFiles != null && new File(mFiles, "game/" + mElf).isFile();
    }

    private void play() {
        startActivity(new Intent(this, GameActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        finish();
    }

    // ---- the screen: a title, a text, a bar, two buttons ----
    private void build() {
        float d = getResources().getDisplayMetrics().density;
        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setGravity(Gravity.CENTER);
        column.setPadding((int) (32 * d), (int) (24 * d), (int) (32 * d), (int) (24 * d));

        TextView title = new TextView(this);
        title.setText(R.string.app_name);
        title.setTextColor(Color.WHITE);
        title.setTextSize(24);
        title.setGravity(Gravity.CENTER);
        column.addView(title);

        mText = new TextView(this);
        mText.setTextColor(0xFFD8DEE6);
        mText.setTextSize(16);
        mText.setGravity(Gravity.CENTER);
        mText.setPadding(0, (int) (16 * d), 0, (int) (16 * d));
        mText.setMaxWidth((int) (560 * d));
        column.addView(mText);

        mBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        mBar.setMax(1000);
        mBar.setVisibility(View.GONE);
        column.addView(mBar, new LinearLayout.LayoutParams((int) (320 * d), ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER);
        row.setPadding(0, (int) (8 * d), 0, (int) (8 * d));
        mFirst = new Button(this);
        mSecond = new Button(this);
        mFirst.setVisibility(View.GONE);
        mSecond.setVisibility(View.GONE);
        row.addView(mFirst);
        row.addView(mSecond);
        column.addView(row);
        mThird = new Button(this);
        mThird.setVisibility(View.GONE);
        mFourth = new Button(this);
        mFourth.setVisibility(View.GONE);
        LinearLayout more = new LinearLayout(this);
        more.setGravity(Gravity.CENTER);
        more.addView(mThird);
        more.addView(mFourth);
        column.addView(more);

        mSmall = new TextView(this);
        mSmall.setTextColor(0xFF8A94A0);
        mSmall.setTextSize(13);
        mSmall.setGravity(Gravity.CENTER);
        column.addView(mSmall);

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xFF0B0E13);
        scroll.addView(column, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(scroll);
    }

    private void say(String text) {
        mText.setText(text);
    }

    private static void button(Button b, String text, View.OnClickListener action) {
        b.setText(text);
        b.setOnClickListener(action);
        b.setVisibility(text == null ? View.GONE : View.VISIBLE);
    }

    private void readGpu() {
        new Thread(() -> {
            String text;
            try {
                System.loadLibrary("main");
                text = gpu(Locale.getDefault().getLanguage());
            } catch (Throwable x) {
                text = Words.in("The game's library does not load:") + " " + x.getMessage();
            }
            String result = text;
            runOnUiThread(() -> {
                mGpu = result;
                mSmall.setText(result);
            });
        }, "gpu").start();
    }

    // ---- the game's files, out of a zip ----
    private void askForZip(String problem) {
        say((problem != null ? problem + "\n\n" : "")
            + Words.in("The game's files are missing. Choose a zip that has them: the one made for the Steam Deck will do, "
                + "or one with the PC's «game» folder.\n\nSave it on the phone first, in Downloads for example."));
        mBar.setVisibility(View.GONE);
        button(mFirst, Words.in("Choose the zip"), v -> pick(PICK));
        button(mSecond, null, null);
        noExtras();
    }

    private void pick(int what) {
        // (every file: a downloaded zip does not always come with a zip's type)
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try {
            startActivityForResult(i, what);
        } catch (ActivityNotFoundException x) {
            if (what != PICK) {
                say(Words.in("This phone has no file picker."));
            } else {
                askForZip(Words.in("This phone has no file picker."));
            }
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK && result == RESULT_OK && data != null && data.getData() != null && mText != null && !mImporting) {
            take(data.getData());
        } else if (request == PICK_FILM && result == RESULT_OK && data != null && data.getData() != null && mText != null && !mImporting) {
            takeFilm(data.getData());
        } else if (request == PICK_MANUAL && result == RESULT_OK && data != null && data.getData() != null && mText != null && !mImporting) {
            Uri manual = data.getData();
            new AlertDialog.Builder(this).setTitle(Words.in("The manual's language"))
                .setItems(LANGUAGES, (d, i) -> takeManual(manual, CODES[i])).show();
        }
    }

    // ---- the printed manual, a PDF made into the pages the main menu's row shows (game_manual.h) ----
    private static final String[] LANGUAGES = { "English", "Français", "Español", "Deutsch", "Italiano" };
    private static final String[] CODES = { "en", "fr", "es", "de", "it" };
    private static final int PAGE_HEIGHT = 2200;

    private void takeManual(Uri manual, String language) {
        mImporting = true;
        mStop = false;
        mOpening = new CancellationSignal();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        say(Words.in("Copying the manual…"));
        mBar.setIndeterminate(true);
        mBar.setVisibility(View.VISIBLE);
        button(mFirst, Words.in("Cancel"), v -> stop());
        button(mSecond, null, null);
        noExtras();
        new Thread(() -> {
            String text = Words.in("The manual is there: the main menu has a new row.");
            File to = new File(mFiles, "game/MANUAL/" + language);
            File part = new File(mFiles, "manual.part"); // (whole, or not there)
            clear(part);
            try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(manual, "r", mOpening);
                 PdfRenderer pdf = new PdfRenderer(fd)) {
                part.mkdirs();
                for (int i = 0; i < pdf.getPageCount(); ++i) {
                    if (mStop) {
                        throw new GameZip.Stopped();
                    }
                    try (PdfRenderer.Page page = pdf.openPage(i);
                         FileOutputStream out = new FileOutputStream(new File(part, String.format(Locale.ROOT, "%02d.jpg", i + 1)))) {
                        int width = Math.max(1, Math.round((float) PAGE_HEIGHT * page.getWidth() / page.getHeight()));
                        Bitmap picture = Bitmap.createBitmap(width, PAGE_HEIGHT, Bitmap.Config.ARGB_8888);
                        picture.eraseColor(Color.WHITE);
                        page.render(picture, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
                        boolean written = picture.compress(Bitmap.CompressFormat.JPEG, 88, out);
                        picture.recycle();
                        if (!written) {
                            throw new IOException(Words.in("Cannot be written:") + " " + (i + 1));
                        }
                    }
                }
                clear(to);
                to.getParentFile().mkdirs();
                if (!part.renameTo(to)) {
                    throw new IOException(Words.in("Cannot be written:") + " " + to.getName());
                }
            } catch (GameZip.Stopped | OperationCanceledException x) {
                text = Words.in("The manual was not copied.");
            } catch (Exception x) {
                Log.e(TAG, "the manual", x);
                text = Words.in("It could not be imported:") + " " + (x.getMessage() != null ? x.getMessage() : x.toString());
            }
            clear(part);
            String result = text;
            runOnUiThread(() -> filmTaken(result));
        }, "manual").start();
    }

    /** A folder of pages of ours taken away, with them. */
    private static void clear(File folder) {
        File[] pages = folder.listFiles();
        if (pages != null) {
            for (File page : pages) {
                page.delete();
            }
        }
        folder.delete();
    }

    // ---- the making of's film, beside the game's own: the main menu has a row for it when it is there (making_of.h) ----
    private void takeFilm(Uri film) {
        mImporting = true;
        mStop = false;
        mOpening = new CancellationSignal();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        say(Words.in("Copying the film…"));
        mBar.setIndeterminate(true);
        mBar.setVisibility(View.VISIBLE);
        button(mFirst, Words.in("Cancel"), v -> stop());
        button(mSecond, null, null);
        noExtras();
        new Thread(() -> {
            String text = Words.in("The film is there: the main menu has a new row.");
            File to = new File(mFiles, "game/FMV/MAKINGOF.PSS");
            File part = new File(to.getPath() + ".part");
            try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(film, "r", mOpening);
                 FileInputStream in = new FileInputStream(fd.getFileDescriptor())) {
                to.getParentFile().mkdirs();
                byte[] block = new byte[256 * 1024];
                int n = in.read(block);
                // (the game's own films' format, a program stream: its first four bytes)
                if (n < 4 || block[0] != 0 || block[1] != 0 || block[2] != 1 || (block[3] & 0xFF) != 0xBA) {
                    throw new GameZip.Problem(Words.in("That file is not a film in the game's format (.PSS)."));
                }
                try (FileOutputStream out = new FileOutputStream(part)) {
                    for (; n > 0; n = in.read(block)) {
                        if (mStop) {
                            throw new GameZip.Stopped();
                        }
                        out.write(block, 0, n);
                    }
                }
                if (to.exists() && !to.delete() || !part.renameTo(to)) {
                    throw new IOException(Words.in("Cannot be written:") + " " + to.getName());
                }
            } catch (GameZip.Stopped | OperationCanceledException x) {
                text = Words.in("The film was not copied.");
            } catch (GameZip.Problem x) {
                text = x.getMessage();
            } catch (Exception x) {
                Log.e(TAG, "the film", x);
                text = Words.in("It could not be imported:") + " " + (x.getMessage() != null ? x.getMessage() : x.toString());
            }
            part.delete();
            String result = text;
            runOnUiThread(() -> filmTaken(result));
        }, "film").start();
    }

    private void filmTaken(String text) {
        mImporting = false;
        if (isDestroyed()) {
            return;
        }
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        mBar.setVisibility(View.GONE);
        say(text);
        button(mFirst, Words.in("Play"), v -> play());
        button(mSecond, Words.in("Share the log"), v -> share());
        extras();
    }

    /** What the player can add to the game's main menu: a film and the printed manual. */
    private void extras() {
        button(mThird, Words.in("Add the making of"), v -> pick(PICK_FILM));
        button(mFourth, Words.in("Add the manual (PDF)"), v -> pick(PICK_MANUAL));
    }

    private void noExtras() {
        button(mThird, null, null);
        button(mFourth, null, null);
    }

    private void take(Uri zip) {
        mImporting = true;
        mStop = false;
        mOpening = new CancellationSignal();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        say(Words.in("Opening the zip…\n\nIf it is in the cloud, the phone downloads all of it before starting."));
        mBar.setIndeterminate(true);
        mBar.setVisibility(View.VISIBLE);
        button(mFirst, Words.in("Cancel"), v -> stop());
        button(mSecond, null, null);
        new Thread(() -> {
            String problem = null;
            try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(zip, "r", mOpening)) {
                if (fd == null || fd.getStatSize() <= 0) {
                    throw new GameZip.Problem(Words.in("The zip cannot be read from there. Save it on the phone first and choose it in Downloads."));
                }
                try (FileInputStream in = new FileInputStream(fd.getFileDescriptor())) {
                    long[] shown = { 0 };
                    new GameZip(in.getChannel(), mElf).extract(new File(mFiles, "game"), (done, total) -> {
                        long now = System.nanoTime();
                        if (now - shown[0] > 200_000_000L) {
                            shown[0] = now;
                            runOnUiThread(() -> progress(done, total));
                        }
                        return !mStop;
                    });
                }
            } catch (GameZip.Stopped | OperationCanceledException x) {
                problem = Words.in("Import cancelled. What is already copied is kept: choosing the same zip goes on from there.");
            } catch (GameZip.Problem x) {
                problem = x.getMessage();
            } catch (Exception x) {
                Log.e(TAG, "the zip", x);
                problem = Words.in("It could not be imported:") + " " + (x.getMessage() != null ? x.getMessage() : x.toString());
            }
            String result = problem;
            runOnUiThread(() -> taken(result));
        }, "zip").start();
    }

    private void progress(long done, long total) {
        if (!mImporting) {
            return;
        }
        mBar.setIndeterminate(false);
        mBar.setProgress((int) (done * 1000 / Math.max(1, total)));
        say(String.format(Locale.getDefault(), Words.in("Copying the game: %1$.1f of %2$.1f GB\n\nDo not close the app."), done / 1e9, total / 1e9));
    }

    private void taken(String problem) {
        mImporting = false;
        if (isDestroyed()) {
            return;
        }
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (problem != null || !ready()) {
            askForZip(problem != null ? problem : Words.in("The game could not be imported."));
            return;
        }
        mBar.setVisibility(View.GONE);
        say(Words.in("The game is ready.\n\nYou can delete the zip from the phone now."));
        button(mFirst, Words.in("Play"), v -> play());
        button(mSecond, null, null);
    }

    private void stop() {
        mStop = true;
        if (mOpening != null) {
            mOpening.cancel();
        }
    }

    // ---- the last run: how it ended, and its log ----
    /** Why the game's process ended the last time, once, when it was a failure. */
    private String lastFailure() {
        SharedPreferences seen = getPreferences(MODE_PRIVATE);
        long before = seen.getLong("exit", 0);
        for (ApplicationExitInfo e : getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 8)) {
            if (!getPackageName().equals(e.getProcessName())) {
                continue;
            }
            if (e.getTimestamp() <= before) {
                return null;
            }
            seen.edit().putLong("exit", e.getTimestamp()).apply();
            return failure(e);
        }
        return null;
    }

    private static String failure(ApplicationExitInfo e) {
        String more = e.getDescription() != null ? " (" + e.getDescription() + ")" : "";
        switch (e.getReason()) {
            case ApplicationExitInfo.REASON_CRASH:
            case ApplicationExitInfo.REASON_CRASH_NATIVE:
                return Words.in("Program error") + more;
            case ApplicationExitInfo.REASON_EXIT_SELF:
                return e.getStatus() != 0 ? Words.in("It closed with error") + " " + e.getStatus() : null;
            case ApplicationExitInfo.REASON_ANR:
                return Words.in("It stopped responding") + more;
            case ApplicationExitInfo.REASON_LOW_MEMORY:
                // (in the background that is what Android does with any app)
                return e.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE ? Words.in("Out of memory") + more : null;
            default:
                return null;
        }
    }

    private void share() {
        StringBuilder s = new StringBuilder();
        s.append("Transformers Armada ").append(getString(R.string.version)).append(", ").append(Build.MANUFACTURER).append(' ')
            .append(Build.MODEL).append(", Android ").append(Build.VERSION.RELEASE).append('\n').append(mGpu).append('\n');
        for (ApplicationExitInfo e : getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 4)) {
            s.append(String.format(Locale.ROOT, "%tF %<tT %s: reason %d, status %d, %s\n", e.getTimestamp(), e.getProcessName(),
                e.getReason(), e.getStatus(), e.getDescription()));
        }
        File runs = new File(mFiles, "runs");
        File[] logs = runs.listFiles((folder, name) -> name.startsWith("play_") && name.endsWith(".err"));
        append(s, new File(runs, "crash.txt"), 12_000, 0);
        if (logs != null) {
            // (the last two: a game started again by a setting has a short one of its own; the newest first, by their names' dates)
            Arrays.sort(logs, (a, b) -> b.getName().compareTo(a.getName()));
            for (int i = 0; i < Math.min(2, logs.length); ++i) {
                append(s, logs[i], 14_000, 30_000);
            }
        }
        Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "Transformers Armada (log)")
            .putExtra(Intent.EXTRA_TEXT, s.toString());
        startActivity(Intent.createChooser(send, Words.in("Share the log")));
    }

    /** A text file's start and end: a log can be longer than what one app hands to another. */
    private static void append(StringBuilder s, File file, int first, int last) {
        if (!file.isFile()) {
            return;
        }
        s.append(String.format(Locale.ROOT, "\n==== %s (%tF %<tT)\n", file.getName(), file.lastModified()));
        try (RandomAccessFile in = new RandomAccessFile(file, "r")) {
            long length = in.length();
            byte[] b = new byte[(int) Math.min(length, first)];
            in.readFully(b);
            s.append(new String(b, StandardCharsets.UTF_8));
            long from = Math.max(b.length, length - last);
            if (last > 0 && from < length) {
                s.append(from > b.length ? "\n[...]\n" : "");
                in.seek(from);
                b = new byte[(int) (length - from)];
                in.readFully(b);
                s.append(new String(b, StandardCharsets.UTF_8));
            }
        } catch (IOException x) {
            s.append(x);
        }
    }
}
