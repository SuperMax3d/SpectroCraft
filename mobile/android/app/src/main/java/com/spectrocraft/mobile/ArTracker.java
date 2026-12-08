// SpectroCraft Mobile - the phone's own position on Android (issue #149, the sound map's AR method).
//
// An ARCore session with no view: a thread owns an off-screen GL context (ARCore writes the camera
// image into a texture, which nothing draws) and reads the camera's pose about 30 times a second.
// Called from C++ (mobile/src/ArTracker_android.cpp). ARCore is optional (AndroidManifest.xml):
// phones without it keep the app and hide the AR method.
package com.spectrocraft.mobile;

import android.app.Activity;
import android.content.Context;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES11Ext;
import android.opengl.GLES20;

import com.google.ar.core.ArCoreApk;
import com.google.ar.core.Camera;
import com.google.ar.core.Config;
import com.google.ar.core.Frame;
import com.google.ar.core.Session;
import com.google.ar.core.TrackingFailureReason;
import com.google.ar.core.TrackingState;

public final class ArTracker
{
    private static final Object lock = new Object();
    private static Session session;
    private static Thread thread;
    private static volatile boolean running;
    private static final float[] matrix = new float[16];
    private static int state;            // 0 off, 1 starting, 2 limited, 3 tracking
    private static String reason = "";

    private ArTracker() {}

    /** ARCore can run here (installed or installable). A first check may still be in progress: false then. */
    public static boolean isSupported (Context context)
    {
        try
        {
            return ArCoreApk.getInstance().checkAvailability (context).isSupported();
        }
        catch (Throwable t)
        {
            return false;
        }
    }

    /** Starts the session (the origin is where the phone is now); "" when it runs, else why not. */
    public static String start (Activity activity)
    {
        stop();
        try
        {
            if (ArCoreApk.getInstance().requestInstall (activity, true) == ArCoreApk.InstallStatus.INSTALL_REQUESTED)
                return "Google Play Services for AR is being installed: start again once it is done.";
            final Session s = new Session (activity);
            final Config config = new Config (s);
            config.setUpdateMode (Config.UpdateMode.LATEST_CAMERA_IMAGE);
            config.setPlaneFindingMode (Config.PlaneFindingMode.DISABLED);
            config.setLightEstimationMode (Config.LightEstimationMode.DISABLED);
            config.setFocusMode (Config.FocusMode.AUTO);
            s.configure (config);
            synchronized (lock)
            {
                session = s;
                state = 1;
                reason = "Starting...";
            }
        }
        catch (Throwable t)
        {
            return "AR could not start: " + t.getMessage();
        }
        running = true;
        thread = new Thread (ArTracker::loop, "SpectroCraft AR");
        thread.start();
        return "";
    }

    public static void stop()
    {
        running = false;
        final Thread t = thread;
        thread = null;
        if (t != null)
        {
            try { t.join (2000); } catch (InterruptedException ignored) {}
        }
        synchronized (lock)
        {
            if (session != null)
            {
                try { session.close(); } catch (Throwable ignored) {}
                session = null;
            }
            state = 0;
            reason = "";
        }
    }

    public static boolean isRunning()
    {
        return running;
    }

    /** [state, the camera pose's 4 x 4 matrix, column-major]. */
    public static float[] pose()
    {
        final float[] out = new float[17];
        synchronized (lock)
        {
            out[0] = state;
            System.arraycopy (matrix, 0, out, 1, 16);
        }
        return out;
    }

    public static String reason()
    {
        synchronized (lock) { return reason; }
    }

    private static String failureText (TrackingFailureReason r)
    {
        switch (r)
        {
            case EXCESSIVE_MOTION:      return "The phone moves too fast.";
            case INSUFFICIENT_FEATURES: return "Not enough to see: more light, less blank walls.";
            case INSUFFICIENT_LIGHT:    return "Too dark.";
            case CAMERA_UNAVAILABLE:    return "The camera is busy (another app or panel).";
            case BAD_STATE:             return "AR is in a bad state: start it again.";
            default:                    return "Starting: move the phone slowly.";
        }
    }

    private static void loop()
    {
        final EGLDisplay display = EGL14.eglGetDisplay (EGL14.EGL_DEFAULT_DISPLAY);
        final int[] version = new int[2];
        EGL14.eglInitialize (display, version, 0, version, 1);
        final int[] attributes = { EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                                   EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                                   EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8,
                                   EGL14.EGL_NONE };
        final EGLConfig[] configs = new EGLConfig[1];
        final int[] count = new int[1];
        EGL14.eglChooseConfig (display, attributes, 0, configs, 0, 1, count, 0);
        final EGLContext context = EGL14.eglCreateContext (display, configs[0], EGL14.EGL_NO_CONTEXT,
                                                           new int[] { EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE }, 0);
        final EGLSurface surface = EGL14.eglCreatePbufferSurface (display, configs[0],
                                                                  new int[] { EGL14.EGL_WIDTH, 1, EGL14.EGL_HEIGHT, 1, EGL14.EGL_NONE }, 0);
        EGL14.eglMakeCurrent (display, surface, surface, context);
        final int[] texture = new int[1];
        GLES20.glGenTextures (1, texture, 0);
        GLES20.glBindTexture (GLES11Ext.GL_TEXTURE_EXTERNAL_OES, texture[0]);

        Session s;
        synchronized (lock) { s = session; }
        try
        {
            if (s == null) return;
            s.setCameraTextureName (texture[0]);
            s.resume();
            while (running)
            {
                final Frame frame = s.update();
                final Camera camera = frame.getCamera();
                final TrackingState tracking = camera.getTrackingState();
                synchronized (lock)
                {
                    if (tracking == TrackingState.TRACKING)
                    {
                        camera.getPose().toMatrix (matrix, 0);
                        state = 3;
                        reason = "";
                    }
                    else if (tracking == TrackingState.PAUSED)
                    {
                        state = 2;
                        reason = failureText (camera.getTrackingFailureReason());
                    }
                    else
                    {
                        state = 0;
                        reason = "Tracking stopped: start it again.";
                    }
                }
                Thread.sleep (30);
            }
        }
        catch (Throwable t)
        {
            synchronized (lock)
            {
                state = 0;
                reason = "AR stopped: " + t.getMessage();
            }
            running = false;
        }
        finally
        {
            if (s != null)
            {
                try { s.pause(); } catch (Throwable ignored) {}
            }
            GLES20.glDeleteTextures (1, texture, 0);
            EGL14.eglMakeCurrent (display, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT);
            EGL14.eglDestroySurface (display, surface);
            EGL14.eglDestroyContext (display, context);
            // No eglTerminate: the default display is shared with the rest of the app.
        }
    }
}
