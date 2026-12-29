package org.tfarmada.recomp;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ApplicationExitInfo;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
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
 * What the icon opens. It goes straight to the game's activity, which has the setup screen for a first start
 * (transformers/src/setup_screen.h). After a crash, or from the icon's own menu (@string/log), it offers the log to send: the
 * app's folder cannot be opened on the phone itself. When the crash was before the game was installed, it takes the game's
 * files out of a .zip the player picks (GameZip), so that a phone the setup screen does not work on has a way in.
 */
public class StartActivity extends Activity {
    private static final String TAG = "TransformersArmada";
    private static final String SHOW = "org.tfarmada.recomp.SHOW";
    private static final int PICK = 1;

    private File mFiles;
    private String mElf;
    private TextView mText;
    private TextView mSmall;
    private ProgressBar mBar;
    private Button mFirst;
    private Button mSecond;
    private Button mThird;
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
        if (mFiles != null && failure == null && !(asked && ready())) {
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
            button(mThird, Words.in("Making of, manual or uninstall"), v -> setup());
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

    /** The game's activity with the setup screen, for what can be added to the main menu (android_main.cpp reads the file, once). */
    private void setup() {
        File again = new File(mFiles, "runs/temp/again.env");
        again.getParentFile().mkdirs();
        try (FileOutputStream out = new FileOutputStream(again)) {
            out.write("TF_SETUP=1\n".getBytes(StandardCharsets.US_ASCII));
        } catch (IOException x) {
            say(Words.in("Cannot be written:") + " " + again.getName());
            return;
        }
        play();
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
        LinearLayout more = new LinearLayout(this);
        more.setGravity(Gravity.CENTER);
        more.addView(mThird);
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
        button(mFirst, Words.in("Choose the zip"), v -> pick());
        button(mSecond, null, null);
        button(mThird, Words.in("Open the setup screen"), v -> play());
    }

    private void pick() {
        // (every file: a downloaded zip does not always come with a zip's type)
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try {
            startActivityForResult(i, PICK);
        } catch (ActivityNotFoundException x) {
            askForZip(Words.in("This phone has no file picker."));
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == PICK && result == RESULT_OK && data != null && data.getData() != null && mText != null && !mImporting) {
            take(data.getData());
        }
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
        button(mThird, null, null);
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
                append(s, logs[i], i == 0 ? 14_000 : 8_000, i == 0 ? 24_000 : 12_000);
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
                if (from > b.length) {
                    // (of what is left out, the lines that tell how the game went as it was played, no more than the newest of them)
                    byte[] middle = new byte[(int) Math.min(from - b.length, 4_000_000)];
                    in.seek(from - middle.length);
                    in.readFully(middle);
                    StringBuilder kept = new StringBuilder();
                    for (String line : new String(middle, StandardCharsets.UTF_8).split("\n")) {
                        if (line.startsWith("[phone]") || line.startsWith("[dynscale]") || line.startsWith("[screen]") || line.startsWith("[gpu]")
                            || line.startsWith("[vulkan window] swapchain")) {
                            kept.append(line).append('\n');
                        }
                    }
                    s.append("\n[...]\n").append(kept.substring(Math.max(0, kept.length() - 30_000))).append("[...]\n");
                }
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
