package org.questros.video;

import android.content.Context;
import android.graphics.ImageFormat;
import android.graphics.Rect;
import android.graphics.YuvImage;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;
import android.util.Size;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.Collections;
import java.util.Comparator;
import java.util.function.Consumer;

final class QuestCamera {
    private static final String SOURCE = "com.meta.extra_metadata.camera_source";
    private static final String POSITION = "com.meta.extra_metadata.position";

    private final CameraManager manager;
    private final String cameraId;
    private final int side;
    private final long interval;
    private final Consumer<String> status;
    private final HandlerThread thread;
    private Handler handler;
    private volatile boolean active = true;
    private boolean opening;
    private CameraDevice device;
    private CameraCaptureSession session;
    private ImageReader reader;
    private byte[] nv21;
    private final ByteArrayOutputStream jpeg = new ByteArrayOutputStream();
    private long nextFrame;

    QuestCamera(Context context, String cameraId, int side, int fps, Consumer<String> status) {
        manager = context.getSystemService(CameraManager.class);
        this.cameraId = cameraId;
        this.side = side;
        thread = new HandlerThread("quest-camera-" + side);
        interval = 1000L / fps;
        this.status = status;
    }

    void start() {
        thread.start();
        handler = new Handler(thread.getLooper());
        handler.post(this::open);
    }

    void stop() {
        active = false;
        handler.post(() -> {
            close();
            if (!opening) {
                thread.quitSafely();
            }
        });
    }

    static String findCamera(Context context, int side, String requestedId)
            throws CameraAccessException {
        CameraManager manager = context.getSystemService(CameraManager.class);
        String[] devices = manager.getCameraIdList();
        if (requestedId != null) {
            if (Arrays.asList(devices).contains(requestedId)) {
                return requestedId;
            }
            throw new IllegalStateException("Caméra " + requestedId + " absente. IDs : "
                    + Arrays.toString(devices));
        }
        for (String id : devices) {
            CameraCharacteristics properties = manager.getCameraCharacteristics(id);
            if (numberTag(properties, SOURCE) == 0 && numberTag(properties, POSITION) == side) {
                return id;
            }
        }
        String fallback = side == 0 ? "50" : "51";
        if (Arrays.asList(devices).contains(fallback)) {
            return fallback;
        }
        throw new IllegalStateException("Caméra introuvable. IDs : " + Arrays.toString(devices));
    }

    private static int numberTag(CameraCharacteristics properties, String name) {
        for (CameraCharacteristics.Key<?> key : properties.getKeys()) {
            if (key.getName().equals(name)) {
                Object value = properties.get(key);
                if (value instanceof Number) {
                    return ((Number) value).intValue();
                }
            }
        }
        return -1;
    }

    @SuppressWarnings("MissingPermission")
    private void open() {
        if (!active) {
            return;
        }
        try {
            String id = cameraId;
            StreamConfigurationMap configuration = manager.getCameraCharacteristics(id)
                    .get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            Size[] sizes = configuration == null ? null
                    : configuration.getOutputSizes(ImageFormat.YUV_420_888);
            if (sizes == null || sizes.length == 0) {
                throw new IllegalStateException("La caméra " + id + " ne propose pas de sortie YUV.");
            }
            Size size = Arrays.stream(sizes).min(Comparator.comparingInt(candidate ->
                    Math.abs(candidate.getWidth() - 1280) +
                    Math.abs(candidate.getHeight() - 960))).get();
            reader = ImageReader.newInstance(size.getWidth(), size.getHeight(),
                    ImageFormat.YUV_420_888, 3);
            reader.setOnImageAvailableListener(this::receive, handler);
            opening = true;
            manager.openCamera(id, new CameraDevice.StateCallback() {
                @Override public void onOpened(CameraDevice opened) {
                    opening = false;
                    if (!active) {
                        opened.close();
                        thread.quitSafely();
                        return;
                    }
                    device = opened;
                    configure("Caméra " + id + " · " + size + " · Publication ROS 2");
                }

                @Override public void onDisconnected(CameraDevice disconnected) {
                    opening = false;
                    disconnected.close();
                    fail("Caméra déconnectée. Rouvre l’application avec le casque porté.", null);
                }

                @Override public void onError(CameraDevice failed, int error) {
                    opening = false;
                    failed.close();
                    fail("Erreur Camera2 " + error + ". Vérifie la permission et le passthrough.", null);
                }
            }, handler);
        } catch (CameraAccessException | RuntimeException error) {
            opening = false;
            fail("Ouverture caméra : " + error.getMessage(), error);
        }
    }

    @SuppressWarnings("deprecation")
    private void configure(String runningStatus) {
        try {
            device.createCaptureSession(Collections.singletonList(reader.getSurface()),
                    new CameraCaptureSession.StateCallback() {
                        @Override public void onConfigured(CameraCaptureSession configured) {
                            if (!active) {
                                configured.close();
                                return;
                            }
                            session = configured;
                            try {
                                CaptureRequest.Builder request =
                                        device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
                                request.addTarget(reader.getSurface());
                                session.setRepeatingRequest(request.build(), null, handler);
                                status.accept(runningStatus);
                            } catch (CameraAccessException | RuntimeException error) {
                                fail("Démarrage de la capture : " + error.getMessage(), error);
                            }
                        }

                        @Override public void onConfigureFailed(CameraCaptureSession failed) {
                            failed.close();
                            fail("Camera2 n’a pas pu configurer la capture.", null);
                        }
                    }, handler);
        } catch (CameraAccessException | RuntimeException error) {
            fail("Configuration caméra : " + error.getMessage(), error);
        }
    }

    private void receive(ImageReader source) {
        if (!active) {
            return;
        }
        try (Image image = source.acquireLatestImage()) {
            long now = SystemClock.elapsedRealtime();
            if (image == null || now < nextFrame) {
                return;
            }
            nextFrame = now + interval;
            Rect crop = image.getCropRect();
            int width = crop.width() & ~1;
            int height = crop.height() & ~1;
            if (width <= 0 || height <= 0) {
                return;
            }
            int pixelCount = width * height;
            int required = pixelCount + pixelCount / 2;
            if (nv21 == null || nv21.length != required) {
                nv21 = new byte[required];
            }
            Image.Plane[] planes = image.getPlanes();
            copyPlane(planes[0], crop.left, crop.top, width, height, nv21, 0, 1);
            copyPlane(planes[2], crop.left / 2, crop.top / 2,
                    width / 2, height / 2, nv21, pixelCount, 2);
            copyPlane(planes[1], crop.left / 2, crop.top / 2,
                    width / 2, height / 2, nv21, pixelCount + 1, 2);
            jpeg.reset();
            YuvImage yuv = new YuvImage(nv21, ImageFormat.NV21, width, height, null);
            if (yuv.compressToJpeg(new Rect(0, 0, width, height), 70, jpeg) && active) {
                MainActivity.nativePublish(side, jpeg.toByteArray());
            }
        } catch (RuntimeException error) {
            fail("Lecture caméra : " + error.getMessage(), error);
        }
    }

    private static void copyPlane(Image.Plane plane, int left, int top,
            int width, int height, byte[] destination, int offset, int step) {
        ByteBuffer bytes = plane.getBuffer();
        int base = bytes.position() + top * plane.getRowStride() + left * plane.getPixelStride();
        for (int y = 0; y < height; y++) {
            int row = base + y * plane.getRowStride();
            if (plane.getPixelStride() == 1 && step == 1) {
                bytes.position(row);
                bytes.get(destination, offset, width);
                offset += width;
            } else {
                for (int x = 0; x < width; x++) {
                    destination[offset] = bytes.get(row + x * plane.getPixelStride());
                    offset += step;
                }
            }
        }
    }

    private void fail(String message, Throwable error) {
        if (active) {
            Log.e(MainActivity.LOG, message, error);
            status.accept(message);
        } else {
            thread.quitSafely();
        }
        active = false;
        close();
    }

    private void close() {
        if (session != null) {
            session.close();
            session = null;
        }
        if (device != null) {
            device.close();
            device = null;
        }
        if (reader != null) {
            reader.close();
            reader = null;
        }
    }
}
