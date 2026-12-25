package dev.sailframe.remote;

import static android.view.ViewGroup.LayoutParams.*;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.graphics.*;
import android.graphics.drawable.GradientDrawable;
import android.media.MediaPlayer;
import android.view.*;
import android.widget.*;

/** Full-bleed Moon Tide scene: static JPEG fallback underneath seamless muted H.264 loop video. */
final class Harbor extends FrameLayout {
    private final ImageView backdrop;
    private final TextureView video;
    private final View rightTint;
    private SurfaceTexture surfaceTexture;
    private Surface surface;
    private MediaPlayer player;
    private boolean wantVideo;
    private int videoW = 1672, videoH = 940;

    Harbor(Context context) {
        super(context);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);

        backdrop = new ImageView(context);
        backdrop.setScaleType(ImageView.ScaleType.MATRIX);
        backdrop.setImageResource(R.drawable.moontide_wide);
        addView(backdrop, MATCH_PARENT, MATCH_PARENT);

        video = new TextureView(context);
        video.setAlpha(0f);
        video.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
            @Override
            public void onSurfaceTextureAvailable(SurfaceTexture st, int w, int h) {
                surfaceTexture = st;
                applyCrop(w, h);
                if (wantVideo && player == null) open();
            }

            @Override
            public void onSurfaceTextureSizeChanged(SurfaceTexture st, int w, int h) {
                applyCrop(w, h);
            }

            @Override
            public boolean onSurfaceTextureDestroyed(SurfaceTexture st) {
                release();
                surfaceTexture = null;
                return true;
            }

            @Override
            public void onSurfaceTextureUpdated(SurfaceTexture st) {}
        });
        addView(video, MATCH_PARENT, MATCH_PARENT);

        View tint = new View(context);
        tint.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[] {0x59171532, 0x00171532, 0x00191631, 0x71191631}));
        addView(tint, MATCH_PARENT, MATCH_PARENT);

        rightTint = new View(context);
        rightTint.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                new int[] {0x001a1a3e, 0x0d1a1a3e, 0x561a1a3e}));
        rightTint.setVisibility(GONE);
        addView(rightTint, MATCH_PARENT, MATCH_PARENT);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        super.onSizeChanged(w, h, oldW, oldH);
        rightTint.setVisibility(w > h ? VISIBLE : GONE);
        applyCrop(w, h);
    }

    void startVideo() {
        wantVideo = true;
        if (backdrop.getDrawable() == null) {
            backdrop.setImageResource(R.drawable.moontide_wide);
        }
        if (surfaceTexture != null && player == null) open();
    }

    void stopVideo() {
        wantVideo = false;
        release();
        backdrop.setImageDrawable(null);
    }

    @Override
    protected void onDetachedFromWindow() {
        release();
        backdrop.setImageDrawable(null);
        super.onDetachedFromWindow();
    }

    private void applyCrop(int viewW, int viewH) {
        if (viewW <= 0 || viewH <= 0 || videoW <= 0 || videoH <= 0) return;
        float fx = viewW > viewH ? 0.28f : 0.20f;
        float fy = viewW > viewH ? 0.48f : 0.32f;

        float scale = Math.max((float) viewW / videoW, (float) viewH / videoH);
        Matrix imgMatrix = new Matrix();
        imgMatrix.setScale(scale, scale);
        imgMatrix.postTranslate((viewW - videoW * scale) * fx, (viewH - videoH * scale) * fy);
        backdrop.setImageMatrix(imgMatrix);

        float sx = (float) videoW / viewW;
        float sy = (float) videoH / viewH;
        Matrix videoMatrix = new Matrix();
        videoMatrix.setScale(sx * scale, sy * scale, viewW * fx, viewH * fy);
        video.setTransform(videoMatrix);
    }

    private void open() {
        if (surfaceTexture == null || player != null) return;
        MediaPlayer mp = null;
        try {
            surface = new Surface(surfaceTexture);
            mp = new MediaPlayer();
            try (AssetFileDescriptor afd = getResources().openRawResourceFd(R.raw.moontide_loop)) {
                mp.setDataSource(afd.getFileDescriptor(), afd.getStartOffset(), afd.getLength());
            }
            mp.setSurface(surface);
            mp.setLooping(true);
            mp.setVolume(0f, 0f);
            mp.setOnVideoSizeChangedListener((p, w, h) -> {
                if (w > 0 && h > 0) {
                    videoW = w;
                    videoH = h;
                    applyCrop(video.getWidth(), video.getHeight());
                }
            });
            mp.setOnInfoListener((p, what, extra) -> {
                if (what == MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START && wantVideo) {
                    video.animate().alpha(1f).setDuration(220).start();
                }
                return false;
            });
            mp.setOnPreparedListener(p -> {
                if (p == player && wantVideo) {
                    p.start();
                    if (video.getAlpha() == 0f) {
                        video.animate().alpha(1f).setDuration(220).start();
                    }
                }
            });
            mp.setOnErrorListener((p, what, extra) -> {
                release();
                return true;
            });
            player = mp;
            mp.prepareAsync();
        } catch (Exception ignored) {
            if (mp != null) {
                try { mp.release(); } catch (Exception ignored2) {}
            }
            release();
        }
    }

    private void release() {
        MediaPlayer mp = player;
        player = null;
        if (mp != null) {
            try { mp.setSurface(null); } catch (Exception ignored) {}
            try { mp.stop(); } catch (Exception ignored) {}
            try { mp.release(); } catch (Exception ignored) {}
        }
        if (surface != null) {
            surface.release();
            surface = null;
        }
        video.animate().cancel();
        video.setAlpha(0f);
    }
}
