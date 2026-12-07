package org.questros.video;

import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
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

import java.util.concurrent.atomic.AtomicBoolean;

public final class MainActivity extends Activity {
    static final String LOG = "QuestRosVideo";
    private static final String CAMERA_PERMISSION = "horizonos.permission.HEADSET_CAMERA";
    private static final int REQUEST_CAMERA = 1;

    private static native String nativeStart(int domainId, String peer);
    private static native void nativeStop();
    static native void nativePublish(byte[] jpeg);
    private static native byte[] nativeTake(int view);

    private TextView status;
    private final ImageView[] views = new ImageView[2];
    private HandlerThread displayThread;
    private final AtomicBoolean displayPending = new AtomicBoolean();
    private WifiManager.MulticastLock multicastLock;
    private QuestCamera camera;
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
            String error = nativeStart(domain, peer);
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
        if (!started) {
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
        if (!started || !resumed || camera != null) {
            return;
        }
        int fps = Math.max(1, Math.min(20, getIntent().getIntExtra("camera_fps", 8)));
        String cameraId = getIntent().getStringExtra("camera_id");
        camera = new QuestCamera(this, cameraId, fps, this::showStatus);
        camera.start();
    }

    private void showStatus(String message) {
        runOnUiThread(() -> status.setText(message));
    }

    @Override protected void onPause() {
        resumed = false;
        if (camera != null) {
            camera.stop();
            camera = null;
        }
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (displayThread != null) {
            displayThread.quitSafely();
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
