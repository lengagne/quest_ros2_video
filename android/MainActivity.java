package org.questros.video;

import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.hardware.camera2.CameraAccessException;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.net.InetAddresses;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.util.concurrent.atomic.AtomicBoolean;

public class MainActivity extends Activity {
    static final String LOG = "QuestRosVideo";
    private static final String CAMERA_PERMISSION = "horizonos.permission.HEADSET_CAMERA";
    private static final int REQUEST_CAMERA = 1;

    private static native String nativeStart(int domainId, String peer, int features);
    private static native void nativeStop();
    static native void nativePublish(int side, byte[] jpeg);
    private static native byte[] nativeTake(int view);

    private static native void nativeRequestXr(boolean enabled);
    private static native String nativeRunXr(Activity activity, int features);
    private static native void nativePanel(Bitmap bitmap);

    // The bit order matches QuestFeature in xr_bridge.hpp.
    private static final String[] FEATURES = {
        "joy", "head_pose", "controller_pose", "controller_twist", "camera_left", "display", "camera_right"
    };
    private static final int[] CAMERA_FEATURES = {1 << 4, 1 << 6};
    private static final int CAPTURE = CAMERA_FEATURES[0] | CAMERA_FEATURES[1];
    private static final int DISPLAY = 1 << 5;
    private int features;

    private Thread xrThread;
    private Bitmap xrPanel;
    private final Bitmap[] xrViews = new Bitmap[2];
    private final Paint panelPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private volatile String panelStatus = "En attente du retour vidéo";
    private volatile boolean panelDirty = true;

    protected boolean usesOpenXrMode() {
        return false;
    }

    private TextView status;
    private final ImageView[] views = new ImageView[2];
    private HandlerThread displayThread;
    private final AtomicBoolean displayPending = new AtomicBoolean();
    private WifiManager.MulticastLock multicastLock;
    private final QuestCamera[] cameras = new QuestCamera[2];
    private final String[] cameraStatus = new String[2];
    private int cameraGeneration;
    private boolean started;
    private boolean resumed;
    private boolean permissionRequested;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(16, 16, 16, 16);
        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(15);
        layout.addView(status);

        LinearLayout displays = new LinearLayout(this);
        layout.addView(displays, new LinearLayout.LayoutParams(-1, 0, 1));
        for (int i = 0; i < views.length; i++) {
            views[i] = new ImageView(this);
            views[i].setBackgroundColor(Color.BLACK);
            views[i].setScaleType(ImageView.ScaleType.FIT_CENTER);
            views[i].setContentDescription(i == 0 ? "Retour gauche" : "Retour droit");
            displays.addView(views[i], new LinearLayout.LayoutParams(0, -1, 1));
        }
        views[1].setVisibility(View.GONE);
        setContentView(layout);

        int domain = getIntent().getIntExtra("ros_domain_id", 63);
        String peer = getIntent().getStringExtra("dds_peer");
        if (peer == null) {
            peer = "";
        }
        if (domain < 0 || domain > 232 || (!peer.isEmpty() &&
                (!InetAddresses.isNumericAddress(peer) || peer.contains(":")))) {
            showStatus("Configuration DDS invalide. Domaine 0–232 et IPv4 attendus.");
            return;
        }
        WifiManager wifi = (WifiManager) getApplicationContext()
                .getSystemService(Context.WIFI_SERVICE);
        if (wifi != null) {
            multicastLock = wifi.createMulticastLock(LOG);
            multicastLock.setReferenceCounted(false);
            try {
                multicastLock.acquire();
            } catch (RuntimeException error) {
                Log.w(LOG, "Verrou multicast indisponible", error);
            }
        }
        try {
            System.loadLibrary("android-ros");
            for (int i = 0; i < FEATURES.length; i++) {
                if ((usesOpenXrMode() || i >= 4) && getIntent().getBooleanExtra(FEATURES[i], true)) {
                    features |= 1 << i;
                }
            }
            if (!getIntent().getBooleanExtra("camera", true)) {
                features &= ~CAPTURE;
            }
            String error = nativeStart(domain, peer, features);
            if (error != null) {
                showStatus("Erreur DDS : " + error);
                return;
            }
        } catch (LinkageError error) {
            Log.e(LOG, "Chargement de ROS 2 impossible", error);
            showStatus("Chargement de ROS 2 impossible. Voir adb logcat.");
            return;
        }
        started = true;
        showStatus("ROS 2, domaine " + domain + " · En attente du retour vidéo");
        if (usesOpenXrMode()) {
            nativeRequestXr(true);
            xrThread = new Thread(() -> {
                String error = nativeRunXr(this, features);
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) {
                        return;
                    }
                    if (error != null) {
                        Toast.makeText(this, "OpenXR : " + error, Toast.LENGTH_LONG).show();
                    }
                    finish();
                });
            }, "quest-openxr");
            xrThread.start();
        }
        if (!usesOpenXrMode() && (features & DISPLAY) == 0) {
            return;
        }
        displayThread = new HandlerThread("quest-display");
        displayThread.start();
        Handler handler = new Handler(displayThread.getLooper());
        handler.post(new Runnable() {
            @Override public void run() {
                updateDisplays();
                handler.postDelayed(this, 65);
            }
        });
    }

    private void updateDisplays() {
        if (usesOpenXrMode()) {
            updateXrPanel();
            return;
        }
        if (!displayPending.compareAndSet(false, true)) {
            return;
        }
        Bitmap left = decode(nativeTake(0));
        Bitmap right = decode(nativeTake(1));
        if (left == null && right == null) {
            displayPending.set(false);
            return;
        }
        runOnUiThread(() -> {
            try {
                if (isDestroyed()) {
                    return;
                }
                if (left != null) {
                    views[0].setImageBitmap(left);
                }
                if (right != null) {
                    views[1].setVisibility(View.VISIBLE);
                    views[1].setImageBitmap(right);
                }
            } finally {
                displayPending.set(false);
            }
        });
    }

    private void updateXrPanel() {
        boolean changed = panelDirty;
        panelDirty = false;
        for (int i = 0; i < xrViews.length; i++) {
            Bitmap frame = (features & DISPLAY) != 0 ? decode(nativeTake(i)) : null;
            if (frame != null) {
                xrViews[i] = frame;
                changed = true;
            }
        }
        if (!changed) {
            return;
        }
        if (xrPanel == null) {
            xrPanel = Bitmap.createBitmap(1024, 512, Bitmap.Config.ARGB_8888);
        }
        Canvas canvas = new Canvas(xrPanel);
        canvas.drawColor(Color.rgb(15, 27, 44));
        panelPaint.setColor(Color.WHITE);
        panelPaint.setTextSize(25);
        canvas.drawText(panelStatus, 22, 33, panelPaint);
        if (xrViews[0] != null && xrViews[1] != null) {
            drawPanelImage(canvas, xrViews[0], 0, 512);
            drawPanelImage(canvas, xrViews[1], 512, 512);
        } else {
            Bitmap frame = xrViews[0] != null ? xrViews[0] : xrViews[1];
            if (frame != null) {
                drawPanelImage(canvas, frame, 0, 1024);
            }
        }
        nativePanel(xrPanel);
    }

    private void drawPanelImage(Canvas canvas, Bitmap bitmap, int left, int width) {
        final int top = 46;
        final int height = 512 - top;
        float scale = Math.min((float) width / bitmap.getWidth(),
                (float) height / bitmap.getHeight());
        float displayWidth = bitmap.getWidth() * scale;
        float displayHeight = bitmap.getHeight() * scale;
        float x = left + (width - displayWidth) / 2;
        float y = top + (height - displayHeight) / 2;
        canvas.drawBitmap(bitmap, null, new RectF(x, y, x + displayWidth, y + displayHeight), panelPaint);
    }

    private Bitmap decode(byte[] jpeg) {
        if (jpeg == null) {
            return null;
        }
        BitmapFactory.Options options = new BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        BitmapFactory.decodeByteArray(jpeg, 0, jpeg.length, options);
        if (options.outWidth <= 0 || options.outHeight <= 0
                || (long) options.outWidth * options.outHeight > 8_500_000L) {
            Log.w(LOG, "Image de retour illisible ou trop grande");
            return null;
        }
        options.inJustDecodeBounds = false;
        return BitmapFactory.decodeByteArray(jpeg, 0, jpeg.length, options);
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        if (!started || (features & CAPTURE) == 0) {
            return;
        }
        if (checkSelfPermission(CAMERA_PERMISSION) == PackageManager.PERMISSION_GRANTED) {
            startCamera();
        } else if (!permissionRequested) {
            permissionRequested = true;
            requestPermissions(new String[]{CAMERA_PERMISSION}, REQUEST_CAMERA);
        }
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions,
            int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQUEST_CAMERA) {
            if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) {
                startCamera();
            } else {
                showStatus("Accès caméra refusé. Autorise la caméra dans les paramètres du casque.");
            }
        }
    }

    private void startCamera() {
        if (!started || !resumed || (features & CAPTURE) == 0
                || cameras[0] != null || cameras[1] != null) {
            return;
        }
        final int generation = ++cameraGeneration;
        final int fps = Math.max(1, Math.min(20, getIntent().getIntExtra("camera_fps", 8)));
        String leftId = getIntent().getStringExtra("camera_id_left");
        if (leftId == null) {
            leftId = getIntent().getStringExtra("camera_id");
        }
        String[] overrides = {leftId, getIntent().getStringExtra("camera_id_right")};
        String selectedLeft = null;
        for (int side = 0; side < cameras.length; side++) {
            if ((features & CAMERA_FEATURES[side]) == 0) {
                continue;
            }

            try {
                String id = QuestCamera.findCamera(this, side, overrides[side]);
                if (side == 1 && id.equals(selectedLeft)) {
                    throw new IllegalArgumentException("L’ID caméra " + id + " est déjà utilisé à gauche.");
                }
                if (side == 0) {
                    selectedLeft = id;
                }
                final int eye = side;
                cameraStatus[side] = "Ouverture de la caméra " + id;
                cameras[side] = new QuestCamera(this, id, side, fps, message ->
                        runOnUiThread(() -> {
                            if (generation == cameraGeneration && resumed) {
                                cameraStatus[eye] = message;
                                showCameraStatus();
                            }
                        }));
                cameras[side].start();
            } catch (CameraAccessException | RuntimeException error) {
                Log.e(LOG, "Sélection caméra " + side, error);
                cameraStatus[side] = error.getMessage() == null ? "Erreur caméra" : error.getMessage();
            }
        }
        showCameraStatus();
    }

    private void showCameraStatus() {
        String left = cameraStatus[0];
        String right = cameraStatus[1];
        if (left == null) {
            showStatus("Droite : " + right);
        } else if (right == null) {
            showStatus("Gauche : " + left);
        } else {
            showStatus("Gauche : " + left + " | Droite : " + right);
        }
    }

    private void showStatus(String message) {
        panelStatus = message;
        panelDirty = true;
        runOnUiThread(() -> status.setText(message));
    }

    @Override protected void onPause() {
        resumed = false;
        ++cameraGeneration;
        for (int side = 0; side < cameras.length; side++) {
            if (cameras[side] != null) {
                cameras[side].stop();
                cameras[side] = null;
            }
            cameraStatus[side] = null;
        }
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (displayThread != null) {
            displayThread.quitSafely();
        }
        if (xrThread != null) {
            nativeRequestXr(false);
            try {
                xrThread.join(1500);
            } catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
            }
        }
        if (started) {
            nativeStop();
        }
        if (multicastLock != null && multicastLock.isHeld()) {
            multicastLock.release();
        }
        super.onDestroy();
    }
}
