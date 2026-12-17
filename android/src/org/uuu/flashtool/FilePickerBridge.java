package org.uuu.flashtool;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;

/**
 * System file/directory picker (SAF) for the firmware fields.
 *
 * The stock Android document UI is used; the picked document URI is mapped back
 * to a normal filesystem path when it lives on shared storage (the app holds
 * all-files access) so libuuu can open the image directly and the path stays
 * valid across restarts. If the URI has no direct path, an already-open file
 * descriptor (/proc/self/fd/N) is used for seekable local content; only as a
 * last resort (non-seekable providers) the content is copied into the app
 * cache. Resolution/copying always runs off the UI thread so multi-GB images
 * never freeze the app.
 */
public final class FilePickerBridge {
    private static final int REQ_PICK = 7101;
    private static boolean sDirectory = false;
    private static final List<ParcelFileDescriptor> sOpenFds = new ArrayList<>();

    private static native void nativeFilePicked(String path);

    private FilePickerBridge() {}

    public static void pick(Context ctx, String title, boolean directory) {
        MainActivity activity = MainActivity.instance;
        if (activity == null) {
            nativeFilePicked(null);
            return;
        }
        sDirectory = directory;
        Intent intent;
        if (directory) {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        } else {
            intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            try {
                Uri downloads = DocumentsContract.buildDocumentUri(
                        "com.android.externalstorage.documents", "primary:Download");
                if (Build.VERSION.SDK_INT >= 26)
                    intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, downloads);
            } catch (Exception ignored) {
            }
        }
        try {
            activity.startActivityForResult(intent, REQ_PICK);
        } catch (Exception e) {
            nativeFilePicked(null);
        }
    }

    static void onActivityResult(Activity activity, int requestCode, int resultCode, Intent data) {
        if (requestCode != REQ_PICK) return;
        if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
            nativeFilePicked(null);
            return;
        }
        final Uri uri = data.getData();
        final boolean directory = sDirectory;
        final Activity act = activity;
        // Never block the Android UI thread: resolving/copying a multi-GB image
        // there would freeze the window (black screen / ANR).
        new Thread(() -> {
            String path = resolvePath(act, uri);
            if (path == null && !directory)
                path = openDescriptorPath(act, uri);
            if (path == null && !directory)
                path = copyToCache(act, uri);
            final String result = path;
            act.runOnUiThread(() -> nativeFilePicked(result));
        }, "uuu-file-pick").start();
    }

    private static boolean isReadable(Activity activity, File f) {
        return f.exists() && f.isFile() && (StorageBridge.hasAccess(activity) || f.canRead());
    }

    private static String resolvePath(Activity activity, Uri uri) {
        try {
            String docId;
            if (uri.toString().contains("/tree/")) {
                try {
                    docId = DocumentsContract.getTreeDocumentId(uri);
                } catch (Exception e) {
                    docId = DocumentsContract.getDocumentId(uri);
                }
            } else {
                docId = DocumentsContract.getDocumentId(uri);
            }
            if (docId != null) {
                String candidate = null;
                if (docId.startsWith("raw:")) {
                    candidate = docId.substring(4);
                } else if (docId.startsWith("/")) {
                    candidate = docId;
                } else {
                    int colon = docId.indexOf(':');
                    if (colon > 0) {
                        String vol = docId.substring(0, colon);
                        String rel = docId.substring(colon + 1);
                        String base = "primary".equalsIgnoreCase(vol)
                                ? Environment.getExternalStorageDirectory().getAbsolutePath()
                                : "/storage/" + vol;
                        candidate = new File(base, rel).getAbsolutePath();
                    }
                }
                if (candidate != null) {
                    File f = new File(candidate);
                    if (isReadable(activity, f))
                        return f.getAbsolutePath();
                }
            }

            // Providers such as Downloads use opaque ids ("msf:1234"); find the
            // real file by its display name in the usual shared folders.
            String name = queryDisplayName(activity, uri);
            if (name != null && !name.isEmpty()) {
                for (File root : sharedRoots(activity)) {
                    File f = new File(root, name);
                    if (isReadable(activity, f))
                        return f.getAbsolutePath();
                }
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    private static String queryDisplayName(Activity activity, Uri uri) {
        try (Cursor c = activity.getContentResolver().query(uri,
                new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (idx >= 0)
                    return c.getString(idx);
            }
        } catch (Exception ignored) {
        }
        return null;
    }

    private static List<File> sharedRoots(Activity activity) {
        List<File> roots = new ArrayList<>();
        roots.add(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS));
        roots.add(Environment.getExternalStorageDirectory());
        roots.add(new File(Environment.getExternalStorageDirectory(), "Documents"));
        roots.add(new File(Environment.getExternalStoragePublicDirectory(
                Environment.DIRECTORY_DOWNLOADS), "firmware"));
        try {
            for (File dir : activity.getExternalFilesDirs(null)) {
                if (dir == null) continue;
                String p = dir.getAbsolutePath();
                int idx = p.indexOf("/Android/");
                if (idx > 0) {
                    File vol = new File(p.substring(0, idx));
                    roots.add(new File(vol, "Download"));
                    roots.add(vol);
                }
            }
        } catch (Exception ignored) {
        }
        return roots;
    }

    private static String openDescriptorPath(Activity activity, Uri uri) {
        ParcelFileDescriptor pfd = null;
        try {
            pfd = activity.getContentResolver().openFileDescriptor(uri, "r");
            if (pfd == null) return null;
            int fd = pfd.getFd();
            if (fd < 0) {
                pfd.close();
                return null;
            }
            // Only seekable files can be used by libuuu via /proc/self/fd/N.
            try {
                android.system.Os.lseek(pfd.getFileDescriptor(), 0, android.system.OsConstants.SEEK_CUR);
            } catch (Exception notSeekable) {
                pfd.close();
                return null;
            }
            synchronized (sOpenFds) {
                sOpenFds.add(pfd);
            }
            return "/proc/self/fd/" + fd;
        } catch (Exception e) {
            if (pfd != null) {
                try { pfd.close(); } catch (Exception ignored) {}
            }
            return null;
        }
    }

    private static long querySize(Activity activity, Uri uri) {
        try (Cursor c = activity.getContentResolver().query(uri,
                new String[]{OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst()) {
                int idx = c.getColumnIndex(OpenableColumns.SIZE);
                if (idx >= 0 && !c.isNull(idx))
                    return c.getLong(idx);
            }
        } catch (Exception ignored) {
        }
        return -1;
    }

    private static String copyToCache(Activity activity, Uri uri) {
        try {
            String name = "picked_" + System.currentTimeMillis();
            try {
                String docId = DocumentsContract.getDocumentId(uri);
                if (docId != null) {
                    int idx = Math.max(docId.lastIndexOf(':'), docId.lastIndexOf('/'));
                    if (idx >= 0 && idx + 1 < docId.length())
                        name = docId.substring(idx + 1);
                }
            } catch (Exception ignored) {
            }
            name = name.replaceAll("[^A-Za-z0-9._-]", "_");
            File dir = new File(activity.getCacheDir(), "picked");
            if (!dir.mkdirs() && !dir.isDirectory()) return null;

            long size = querySize(activity, uri);
            if (size > 0 && dir.getUsableSpace() < size + (64L << 20))
                return null; // not enough room — don't fill storage / crash

            File out = new File(dir, name);
            try (InputStream in = activity.getContentResolver().openInputStream(uri);
                 FileOutputStream os = new FileOutputStream(out)) {
                if (in == null) return null;
                byte[] buf = new byte[1 << 20];
                int n;
                while ((n = in.read(buf)) > 0)
                    os.write(buf, 0, n);
            }
            return out.getAbsolutePath();
        } catch (Exception e) {
            return null;
        }
    }
}
