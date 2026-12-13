package dev.sailframe.remote.video;

import android.graphics.SurfaceTexture;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.os.Handler;
import android.view.Surface;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;

import static android.opengl.EGL14.*;
import static android.opengl.GLES11Ext.GL_TEXTURE_EXTERNAL_OES;
import static android.opengl.GLES20.*;

/** EGL resources belonging to one VideoPipe. The window belongs to Android, not to this object. */
final class TextureStage implements AutoCloseable {
    // An oversized triangle covers the viewport without a diagonal sampling seam.
    private static final String VERTEX = """
            attribute vec2 corner;
            uniform mat4 sampling;
            varying highp vec2 uv;
            void main() {
                gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
                uv = (sampling * vec4(corner, 0.0, 1.0)).xy;
            }
            """;
    private static final String FRAGMENT = """
            #extension GL_OES_EGL_image_external : require
            precision highp float;
            uniform samplerExternalOES frame;
            varying highp vec2 uv;
            void main() {
                gl_FragColor = vec4(texture2D(frame, uv).rgb, 1.0);
            }
            """;

    private EGLDisplay display = EGL_NO_DISPLAY;
    private EGLContext context = EGL_NO_CONTEXT;
    private EGLSurface parking = EGL_NO_SURFACE;
    private EGLSurface window = EGL_NO_SURFACE;
    private SurfaceTexture frames;
    private Surface producer;
    private int width, height, sampling;
    private final int[] result = new int[1];
    private final float[] matrix = new float[16];
    private final FloatBuffer triangle = ByteBuffer.allocateDirect(6 * Float.BYTES)
            .order(ByteOrder.nativeOrder()).asFloatBuffer();

    Surface open(Surface target, SurfaceTexture.OnFrameAvailableListener listener, Handler handler) {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        int[] version = new int[2];
        egl(display != EGL_NO_DISPLAY && eglInitialize(display, version, 0, version, 1), "display");
        EGLConfig config = chooseRgba();
        context = eglCreateContext(display, config, EGL_NO_CONTEXT,
                new int[]{EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE}, 0);
        egl(context != EGL_NO_CONTEXT, "context");

        // During native detachment the old consumer still needs a current GL context.
        parking = eglCreatePbufferSurface(display, config,
                new int[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE}, 0);
        egl(parking != EGL_NO_SURFACE, "parking");
        window = eglCreateWindowSurface(display, config, target, new int[]{EGL_NONE}, 0);
        egl(window != EGL_NO_SURFACE && eglMakeCurrent(display, window, window, context), "window");
        // On HarmonyOS BLASTBufferQueue, interval 0 triggers NO_BUFFER_AVAILABLE and
        // 21% legacy jank even at 30 FPS; interval 1 keeps swap pacing smooth (<1% jank).
        egl(eglSwapInterval(display, 1), "swap interval");
        width = dimension(EGL_WIDTH);
        height = dimension(EGL_HEIGHT);

        bindProgram();
        glGenTextures(1, result, 0);
        int name = result[0];
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, name);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        checkGl();
        frames = new SurfaceTexture(name);
        frames.setDefaultBufferSize(width, height);
        frames.setOnFrameAvailableListener(listener, handler);
        producer = new Surface(frames);
        return producer;
    }

    private EGLConfig chooseRgba() {
        int[] requirements = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
        int[] matches = new int[1];
        egl(eglChooseConfig(display, requirements, 0, null, 0, 0, matches, 0), "configs");
        EGLConfig[] configs = new EGLConfig[matches[0]];
        egl(eglChooseConfig(display, requirements, 0, configs, 0, configs.length, matches, 0), "config");
        for (int i = 0; i < matches[0]; i++) {
            // eglChooseConfig sets minimum component sizes; avoid a floating-point config.
            if (eglGetConfigAttrib(display, configs[i], EGL_BUFFER_SIZE, result, 0)
                    && result[0] == 32) return configs[i];
        }
        throw new IllegalStateException("RGBA8888 unavailable");
    }

    private void bindProgram() {
        int shader = glCreateProgram();
        attach(shader, GL_VERTEX_SHADER, VERTEX);
        attach(shader, GL_FRAGMENT_SHADER, FRAGMENT);
        glBindAttribLocation(shader, 0, "corner");
        glLinkProgram(shader);
        glGetProgramiv(shader, GL_LINK_STATUS, result, 0);
        if (result[0] == 0) throw new IllegalStateException(glGetProgramInfoLog(shader));
        glUseProgram(shader);
        sampling = glGetUniformLocation(shader, "sampling");
        glUniform1i(glGetUniformLocation(shader, "frame"), 0);
        triangle.put(new float[]{0, 0, 2, 0, 0, 2});
        triangle.flip();
        glVertexAttribPointer(0, 2, GL_FLOAT, false, 0, triangle);
        glEnableVertexAttribArray(0);
    }

    private void attach(int program, int type, String code) {
        int id = glCreateShader(type);
        glShaderSource(id, code);
        glCompileShader(id);
        glGetShaderiv(id, GL_COMPILE_STATUS, result, 0);
        if (result[0] == 0) throw new IllegalStateException(glGetShaderInfoLog(id));
        glAttachShader(program, id);
        glDeleteShader(id);
    }

    private int dimension(int attribute) {
        egl(eglQuerySurface(display, window, attribute, result, 0), "dimensions");
        return Math.max(1, result[0]);
    }

    boolean resize(int w, int h) {
        if (w == width && h == height) return false;
        width = w;
        height = h;
        return true;
    }

    void swap() {
        frames.getTransformMatrix(matrix);
        glViewport(0, 0, width, height);
        glUniformMatrix4fv(sampling, 1, false, matrix, 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        egl(eglSwapBuffers(display, window), "swap");
    }

    private static void checkGl() {
        int code = glGetError();
        if (code != GL_NO_ERROR) throw new IllegalStateException("GL: " + Integer.toHexString(code));
    }

    private static void egl(boolean ok, String step) {
        if (!ok) throw new IllegalStateException("EGL " + step + ": " + Integer.toHexString(eglGetError()));
    }

    void detachWindow() {
        if (window == EGL_NO_SURFACE) return;
        eglMakeCurrent(display, parking, parking, context);
        eglDestroySurface(display, window);
        window = EGL_NO_SURFACE;
    }

    @Override public void close() {
        if (frames != null) frames.setOnFrameAvailableListener(null);
        if (producer != null) producer.release();
        if (frames != null) frames.release();
        if (display == EGL_NO_DISPLAY) return;
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (parking != EGL_NO_SURFACE) eglDestroySurface(display, parking);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        eglTerminate(display);
        eglReleaseThread();
    }
}
