// SPDX-License-Identifier: GPL-3.0-or-later
// The app's activity (lane A1): SDL's, with the game linked into libmain.so (SDL with it, static), and the one
// piece of Android the game needs from Java: the system folder picker for the one-time import of the game files
// (platform/android/host_android.cpp pick_import_folder, as iOS's document picker).
//
// The picker (ACTION_OPEN_DOCUMENT_TREE) gives a content URI, not a path the game can read: the chosen folder's
// game files (by name, as app_mode.hpp's import takes them) are copied into the staging folder the game named, then
// nativeFolderChosen hands it over; the game moves them into GameData and removes the staging folder.
package io.github.ra2native;

import android.app.AlertDialog;
import android.content.ContentResolver;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.DocumentsContract;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.HapticFeedbackConstants;
import android.view.RoundedCorner;
import android.view.View;
import android.view.WindowInsets;
import android.widget.TextView;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Locale;

public class RA2Activity extends SDLActivity {
    private static final String TAG = "RA2Native";
    private static final int PICK_GAME_FOLDER = 0x5241;
    private static final int PICK_MOD_ARCHIVES = 0x5242;

    // The chosen folder's files are copied (top level only, as the import reads) when their names end so; the game
    // picks the ones it wants among them (game_files.hpp import_wanted).
    private static final String[] GAME_FILE_SUFFIXES = {
        ".mix", ".mmx", ".map", ".mpr", ".ini", ".csf", ".pkt", ".exe", ".dll"
    };

    private static String pickDestination;
    private static long pickToken, pickFinisher;

    @Override
    protected String[] getLibraries() {
        // Red Alert 2 alone links SDL into the game (libmain.so). The two-game app shares one libSDL3.so between its
        // host (libmain.so) and the two engines it loads (libra2-engine.so, libyr-engine.so), so SDL comes first.
        String dir = getApplicationInfo().nativeLibraryDir;
        if (dir != null && new File(dir, "libSDL3.so").exists()) return new String[] { "SDL3", "main" };
        return new String[] { "main" };
    }

    // The staging folder with the chosen folder's game files, or null (cancelled, nothing found, or the copy failed);
    // pick and finisher are the native side's, handed back (host_android.cpp).
    static native void nativeFolderChosen(String path, long pick, long finisher);

    private static void folderChosen(String path) {
        long token = pickToken, finisher = pickFinisher;
        pickToken = 0;
        pickFinisher = 0;
        nativeFolderChosen(path, token, finisher);
    }

    // From the game's thread (host_android.cpp hostos::haptic, lane A2): 0 a hold, 1 a touch control's button. The view's
    // haptic feedback follows the system's touch feedback setting (no VIBRATE permission needed).
    public static void haptic(int kind) {
        final SDLActivity activity = mSingleton;
        if (activity == null) return;
        activity.runOnUiThread(() -> {
            View view = activity.getWindow() != null ? activity.getWindow().getDecorView() : null;
            if (view == null) return;
            view.performHapticFeedback(kind == 0 ? HapticFeedbackConstants.LONG_PRESS
                                                 : HapticFeedbackConstants.VIRTUAL_KEY);
        });
    }

    // From the game's thread (host_android.cpp hostos::usable_rect, lane A3): the screen's edges the game keeps clear,
    // in the window's pixels, left, top, right, bottom: the camera cut-out's safe insets, and left and right the
    // rounded corners' radii (a corner's curve ends that far in from the side, so the picture's corners, the Skip
    // button and the touch controls stay whole). Not SDL's safe area: that also takes the back gesture's strips at
    // both sides, which the game can use. All zero before the window is attached.
    // Landscape whatever SDL asks (lane A3): SDL turns its orientation hint into "user landscape", which a phone locked
    // upright, or one started behind the lock screen, can keep upright; the manifest's sensorLandscape ignores the lock.
    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        super.setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    public static int[] screenInsets() {
        int[] r = new int[4];
        final SDLActivity activity = mSingleton;
        if (activity == null || activity.getWindow() == null) return r;
        WindowInsets in = activity.getWindow().getDecorView().getRootWindowInsets();
        if (in == null) return r;
        DisplayCutout cut = in.getDisplayCutout();
        if (cut != null) {
            r[0] = cut.getSafeInsetLeft();
            r[1] = cut.getSafeInsetTop();
            r[2] = cut.getSafeInsetRight();
            r[3] = cut.getSafeInsetBottom();
        }
        if (Build.VERSION.SDK_INT >= 31) {
            int[][] corners = {{RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_BOTTOM_LEFT},
                               {RoundedCorner.POSITION_TOP_RIGHT, RoundedCorner.POSITION_BOTTOM_RIGHT}};
            for (int side = 0; side < 2; ++side) {
                for (int position : corners[side]) {
                    RoundedCorner corner = in.getRoundedCorner(position);
                    if (corner != null) r[side * 2] = Math.max(r[side * 2], corner.getRadius());
                }
            }
        }
        return r;
    }

    // From the game's thread (host_android.cpp): shows the picker; the answer comes back through nativeFolderChosen.
    public static boolean pickFolder(String destination, long pick, long finisher) {
        final SDLActivity activity = mSingleton;
        if (!(activity instanceof RA2Activity)) return false;
        pickDestination = destination;
        pickToken = pick;
        pickFinisher = finisher;
        activity.runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            try {
                activity.startActivityForResult(intent, PICK_GAME_FOLDER);
            } catch (Exception e) {
                Log.e(TAG, "folder picker: " + e);
                folderChosen(null);
            }
        });
        return true;
    }

    // From the launcher's thread (host_android.cpp pick_mod_archives, lane A3): mods as .zip or .rar files, chosen in
    // the system's document picker (any number), copied into destination (the app's Mods folder, which other apps
    // and a computer over USB cannot write on Android 11 and later); the game unpacks them at its next start
    // (platform/sdl/mod_import.cpp). The answer: destination when one or more were copied, else null.
    public static boolean pickModArchives(String destination, long pick, long finisher) {
        final SDLActivity activity = mSingleton;
        if (!(activity instanceof RA2Activity)) return false;
        pickDestination = destination;
        pickToken = pick;
        pickFinisher = finisher;
        activity.runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/zip", "application/x-zip-compressed", "application/vnd.rar", "application/x-rar-compressed",
                "application/x-rar", "application/octet-stream"
            });
            intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            try {
                activity.startActivityForResult(intent, PICK_MOD_ARCHIVES);
            } catch (Exception e) {
                Log.e(TAG, "mod picker: " + e);
                folderChosen(null);
            }
        });
        return true;
    }

    private String copyModArchives(Intent data, File destination) {
        ArrayList<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null)
            for (int i = 0; i < data.getClipData().getItemCount(); ++i) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        destination.mkdirs();
        int copied = 0;
        for (Uri uri : uris) {
            String name = null;
            try (Cursor c = getContentResolver().query(uri, new String[] { DocumentsContract.Document.COLUMN_DISPLAY_NAME },
                                                        null, null, null)) {
                if (c != null && c.moveToFirst()) name = c.getString(0);
            } catch (Exception e) {
                Log.e(TAG, "mod import: " + e);
            }
            String lower = name == null ? "" : name.toLowerCase(Locale.ROOT);
            if (name == null || name.contains("/") || name.startsWith(".") ||
                !(lower.endsWith(".zip") || lower.endsWith(".rar"))) {
                Log.i(TAG, "mod import: skipped " + name + " (not a .zip or .rar)");
                continue;
            }
            File out = new File(destination, name);
            File part = new File(destination, name + ".part");
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream o = new FileOutputStream(part)) {
                byte[] buf = new byte[1 << 20];
                for (int n; in != null && (n = in.read(buf)) > 0;) o.write(buf, 0, n);
            } catch (Exception e) {
                Log.e(TAG, "mod import: " + name + ": " + e);
                part.delete();
                continue;
            }
            out.delete();
            if (part.renameTo(out)) ++copied;
            Log.i(TAG, "mod import: " + name);
        }
        return copied > 0 ? destination.getPath() : null;
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == PICK_MOD_ARCHIVES) {
            final String destination = pickDestination;
            if (resultCode != RESULT_OK || data == null || destination == null) {
                folderChosen(null);
                return;
            }
            new Thread(() -> folderChosen(copyModArchives(data, new File(destination))), "RA2 mod import").start();
            return;
        }
        if (requestCode != PICK_GAME_FOLDER) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        final Uri tree = resultCode == RESULT_OK && data != null ? data.getData() : null;
        final String destination = pickDestination;
        if (tree == null || destination == null) {
            folderChosen(null);
            return;
        }
        final TextView status = new TextView(this);
        status.setPadding(48, 32, 48, 32);
        status.setText("Looking for the game files…");
        final AlertDialog dialog = new AlertDialog.Builder(this)
            .setTitle("Copying the game files")
            .setView(status)
            .setCancelable(false)
            .create();
        dialog.show();
        new Thread(() -> {
            String result = copyGameFiles(tree, new File(destination), status);
            runOnUiThread(dialog::dismiss);
            folderChosen(result);
        }, "RA2 import").start();
    }

    private static boolean wanted(String name) {
        String lower = name.toLowerCase(Locale.ROOT);
        if (lower.startsWith("._")) return false;
        for (String suffix : GAME_FILE_SUFFIXES) if (lower.endsWith(suffix)) return true;
        return false;
    }

    private static void deleteTree(File f) {
        File[] children = f.listFiles();
        if (children != null) for (File c : children) deleteTree(c);
        f.delete();
    }

    // The tree's top-level game files into destination (emptied first); destination's path, or null.
    private String copyGameFiles(Uri tree, File destination, TextView status) {
        ContentResolver resolver = getContentResolver();
        String treeId = DocumentsContract.getTreeDocumentId(tree);
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, treeId);
        ArrayList<String[]> files = new ArrayList<>();
        long total = 0;
        String[] columns = {
            DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE
        };
        try (Cursor c = resolver.query(children, columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                String id = c.getString(0), name = c.getString(1), mime = c.getString(2);
                if (name == null || DocumentsContract.Document.MIME_TYPE_DIR.equals(mime) || !wanted(name)) continue;
                files.add(new String[] { id, name });
                total += c.isNull(3) ? 0 : c.getLong(3);
            }
        } catch (Exception e) {
            Log.e(TAG, "import: listing the folder: " + e);
            return null;
        }
        Log.i(TAG, "import: " + files.size() + " game files, " + (total >> 20) + " MB");
        if (files.isEmpty()) return null;
        deleteTree(destination);
        if (!destination.mkdirs()) {
            Log.e(TAG, "import: cannot make " + destination);
            return null;
        }
        byte[] buffer = new byte[1 << 20];
        long copied = 0;
        int index = 0;
        for (String[] f : files) {
            ++index;
            final String line = String.format(Locale.ROOT, "%s\n%d of %d files, %d of %d MB", f[1], index, files.size(),
                                              copied >> 20, total >> 20);
            runOnUiThread(() -> status.setText(line));
            Uri document = DocumentsContract.buildDocumentUriUsingTree(tree, f[0]);
            try (InputStream in = resolver.openInputStream(document);
                 OutputStream out = new FileOutputStream(new File(destination, f[1]))) {
                int n;
                while ((n = in.read(buffer)) > 0) {
                    out.write(buffer, 0, n);
                    copied += n;
                }
            } catch (Exception e) {
                Log.e(TAG, "import: copying " + f[1] + ": " + e);
                deleteTree(destination);
                return null;
            }
        }
        return destination.getAbsolutePath();
    }
}
