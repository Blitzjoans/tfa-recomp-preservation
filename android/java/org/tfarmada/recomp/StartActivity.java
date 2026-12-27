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
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Locale;

/**
 * What the icon opens. With the game's files there it goes straight to the game; without them it takes them out of a .zip the
 * player picks (GameZip). After a crash, or from the icon's own menu ("Registro"), it offers the log to send: the app's folder
 * cannot be opened on the phone itself.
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
    private String mGpu = "";
    private volatile boolean mImporting;
    private volatile boolean mStop;
    private CancellationSignal mOpening;

    /** What the phone's GPU has of what the renderer needs (gpu_check.cpp). */
    static native String gpu();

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
            say("No se puede abrir la carpeta de la aplicación.");
        } else if (!ready()) {
            askForZip(null);
        } else {
            say(failure != null ? "La última vez el juego se cerró por un fallo:\n" + failure
                    + "\n\nPuedes compartir el registro para saber por qué."
                : "El juego está instalado. Desde aquí puedes compartir el registro de la última partida.");
            button(mFirst, "Jugar", v -> play());
            button(mSecond, "Compartir el registro", v -> share());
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
                text = gpu();
            } catch (Throwable x) {
                text = "La librería del juego no carga: " + x.getMessage();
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
            + "Faltan los archivos del juego. Elige un zip que los lleve: sirve el mismo que hiciste para la Steam Deck, "
            + "o uno con la carpeta «game» del PC.\n\nGuárdalo antes en el móvil, por ejemplo en Descargas.");
        mBar.setVisibility(View.GONE);
        button(mFirst, "Elegir el zip", v -> pick());
        button(mSecond, null, null);
    }

    private void pick() {
        // (every file: a downloaded zip does not always come with a zip's type)
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try {
            startActivityForResult(i, PICK);
        } catch (ActivityNotFoundException x) {
            askForZip("Este móvil no tiene un selector de archivos.");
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
        say("Abriendo el zip…\n\nSi está en la nube, el móvil lo descarga entero antes de empezar.");
        mBar.setIndeterminate(true);
        mBar.setVisibility(View.VISIBLE);
        button(mFirst, "Cancelar", v -> stop());
        button(mSecond, null, null);
        new Thread(() -> {
            String problem = null;
            try (ParcelFileDescriptor fd = getContentResolver().openFileDescriptor(zip, "r", mOpening)) {
                if (fd == null || fd.getStatSize() <= 0) {
                    throw new GameZip.Problem("Desde ahí no se puede leer el zip. Guárdalo antes en el móvil y elígelo en Descargas.");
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
                problem = "Importación cancelada. Lo ya copiado se conserva: al elegir el mismo zip sigue desde ahí.";
            } catch (GameZip.Problem x) {
                problem = x.getMessage();
            } catch (Exception x) {
                Log.e(TAG, "the zip", x);
                problem = "No se ha podido importar: " + (x.getMessage() != null ? x.getMessage() : x.toString());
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
        say(String.format(Locale.ROOT, "Copiando el juego: %.1f de %.1f GB\n\nNo cierres la aplicación.", done / 1e9, total / 1e9));
    }

    private void taken(String problem) {
        mImporting = false;
        if (isDestroyed()) {
            return;
        }
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (problem != null || !ready()) {
            askForZip(problem != null ? problem : "No se ha podido importar el juego.");
            return;
        }
        mBar.setVisibility(View.GONE);
        say("El juego está listo.\n\nYa puedes borrar el zip del móvil.");
        button(mFirst, "Jugar", v -> play());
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
                return "Error del programa" + more;
            case ApplicationExitInfo.REASON_EXIT_SELF:
                return e.getStatus() != 0 ? "Se cerró con el error " + e.getStatus() : null;
            case ApplicationExitInfo.REASON_ANR:
                return "Dejó de responder" + more;
            case ApplicationExitInfo.REASON_LOW_MEMORY:
                // (in the background that is what Android does with any app)
                return e.getImportance() <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_VISIBLE ? "Falta de memoria" + more : null;
            default:
                return null;
        }
    }

    private void share() {
        StringBuilder s = new StringBuilder();
        s.append("Transformers Armada ").append(getString(R.string.version)).append(", ").append(Build.MANUFACTURER).append(' ')
            .append(Build.MODEL).append(", Android ").append(Build.VERSION.RELEASE).append('\n').append(mGpu).append('\n');
        for (ApplicationExitInfo e : getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(null, 0, 4)) {
            s.append(String.format(Locale.ROOT, "%tF %<tT %s: motivo %d, estado %d, %s\n", e.getTimestamp(), e.getProcessName(),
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
        Intent send = new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "Registro de Transformers Armada")
            .putExtra(Intent.EXTRA_TEXT, s.toString());
        startActivity(Intent.createChooser(send, "Compartir el registro"));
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
