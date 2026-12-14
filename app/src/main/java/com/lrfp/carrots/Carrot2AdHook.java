package com.lrfp.carrots;

import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicBoolean;

import io.github.libxposed.api.XposedInterface;
import io.github.libxposed.api.XposedModule;

final class Carrot2AdHook {
    private static final String AD_HELPER_CLASS = "com.carrot.iceworld.AdHelper";
    private static final String GL_VIEW_CLASS = "org.cocos2dx.lib.Cocos2dxGLSurfaceView";

    private static final Handler MAIN_HANDLER = new Handler(Looper.getMainLooper());
    private static final AtomicBoolean REWARD_DISPATCH_PENDING = new AtomicBoolean(false);

    private Carrot2AdHook() {
    }

    static void install(XposedModule module, ClassLoader classLoader) {
        final Class<?> adHelperClass;
        try {
            adHelperClass = Class.forName(AD_HELPER_CLASS, false, classLoader);
        } catch (Throwable throwable) {
            module.log(Log.ERROR, ModuleMain.TAG, "Unable to locate " + AD_HELPER_CLASS, throwable);
            return;
        }

        final Method runNativeCallback = findMethodOptional(adHelperClass, "runNativeCallback");
        final Method jniLandingPageClose = findMethodOptional(adHelperClass, "jniLandingPageClose");

        hookNoOp(module, adHelperClass, "initWindmillSdk", "carrot2-init-windmill");
        hookNoOp(module, adHelperClass, "loadRewardAd", "carrot2-load-reward");
        hookNoOp(module, adHelperClass, "createChannelAd", "carrot2-create-channel");
        hookNoOp(module, adHelperClass, "checkIsAdClosed", "carrot2-check-closed");

        hookReturnConstant(module, adHelperClass, "isRewardAdReady", Boolean.TRUE, "carrot2-ad-ready");
        hookReturnConstant(module, adHelperClass, "isLeftPlatformATimes", Boolean.TRUE, "carrot2-left-times");
        hookReturnConstant(module, adHelperClass, "checkAdVedio", 1, "carrot2-check-ad", String.class);

        try {
            Method showAdVedio = adHelperClass.getDeclaredMethod("showAdVedio", String.class);
            module.hook(showAdVedio)
                    .setId("carrot2-show-ad")
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> {
                        Object positionArg = chain.getArg(0);
                        String position = positionArg != null ? String.valueOf(positionArg) : "";
                        dispatchReward(module, classLoader, runNativeCallback, jniLandingPageClose, position);
                        return null;
                    });
            module.log(Log.INFO, ModuleMain.TAG, "Hooked AdHelper.showAdVedio");
        } catch (Throwable throwable) {
            module.log(Log.ERROR, ModuleMain.TAG, "Unable to hook AdHelper.showAdVedio", throwable);
        }
    }

    private static void dispatchReward(
            XposedModule module,
            ClassLoader classLoader,
            Method runNativeCallback,
            Method jniLandingPageClose,
            String position
    ) {
        if (!REWARD_DISPATCH_PENDING.compareAndSet(false, true)) {
            module.log(Log.DEBUG, ModuleMain.TAG, "Skip duplicate reward dispatch for position=" + position);
            return;
        }

        MAIN_HANDLER.post(() -> {
            REWARD_DISPATCH_PENDING.set(false);
            try {
                if (runNativeCallback != null) {
                    runNativeCallback.invoke(null);
                    module.log(Log.INFO, ModuleMain.TAG, "Skipped ad and granted reward for position=" + position);
                    return;
                }
                if (jniLandingPageClose != null) {
                    queueNativeCloseFallback(classLoader, jniLandingPageClose);
                    module.log(Log.INFO, ModuleMain.TAG, "Skipped ad (fallback) and granted reward for position=" + position);
                    return;
                }
                module.log(Log.ERROR, ModuleMain.TAG, "No reward callback method available for position=" + position);
            } catch (Throwable throwable) {
                module.log(Log.ERROR, ModuleMain.TAG, "Failed to dispatch reward for position=" + position, throwable);
            }
        });
    }

    private static void queueNativeCloseFallback(ClassLoader classLoader, Method jniLandingPageClose)
            throws ReflectiveOperationException {
        Class<?> glViewClass = Class.forName(GL_VIEW_CLASS, false, classLoader);
        Method getInstance = glViewClass.getMethod("getInstance");
        Object glView = getInstance.invoke(null);
        if (glView == null) {
            throw new IllegalStateException("Cocos2dxGLSurfaceView.getInstance() returned null");
        }
        Method queueEvent = glViewClass.getMethod("queueEvent", Runnable.class);
        queueEvent.invoke(glView, (Runnable) () -> {
            try {
                jniLandingPageClose.invoke(null);
            } catch (Throwable ignored) {
                // Protective fallback
            }
        });
    }

    private static void hookNoOp(
            XposedModule module,
            Class<?> targetClass,
            String methodName,
            String hookId,
            Class<?>... parameterTypes
    ) {
        try {
            Method method = targetClass.getDeclaredMethod(methodName, parameterTypes);
            module.hook(method)
                    .setId(hookId)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> null);
        } catch (Throwable throwable) {
            module.log(Log.WARN, ModuleMain.TAG, "Unable to hook " + targetClass.getSimpleName() + "." + methodName, throwable);
        }
    }

    private static void hookReturnConstant(
            XposedModule module,
            Class<?> targetClass,
            String methodName,
            Object constant,
            String hookId,
            Class<?>... parameterTypes
    ) {
        try {
            Method method = targetClass.getDeclaredMethod(methodName, parameterTypes);
            module.hook(method)
                    .setId(hookId)
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> constant);
        } catch (Throwable throwable) {
            module.log(Log.WARN, ModuleMain.TAG, "Unable to hook " + targetClass.getSimpleName() + "." + methodName, throwable);
        }
    }

    private static Method findMethodOptional(Class<?> targetClass, String methodName, Class<?>... parameterTypes) {
        try {
            Method method = targetClass.getDeclaredMethod(methodName, parameterTypes);
            method.setAccessible(true);
            return method;
        } catch (Throwable ignored) {
            return null;
        }
    }
}
