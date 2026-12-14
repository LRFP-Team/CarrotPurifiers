package com.lrfp.carrots;

import android.content.pm.ApplicationInfo;
import android.os.Bundle;
import android.util.Log;

import java.io.File;
import java.lang.reflect.Method;
import java.util.concurrent.atomic.AtomicBoolean;

import io.github.libxposed.api.XposedInterface;
import io.github.libxposed.api.XposedModule;

final class Carrot2PropCountHook {
    private static final String CARROT_ACTIVITY_CLASS = "com.carrot.iceworld.CarrotFantasy";
    private static final String NATIVE_LIB_NAME = "carrots_native";

    private static final AtomicBoolean NATIVE_LOADED = new AtomicBoolean(false);
    private static final AtomicBoolean PATCH_APPLIED = new AtomicBoolean(false);

    private Carrot2PropCountHook() {
    }

    static void install(XposedModule module, ClassLoader classLoader) {
        if (!loadNativeLibrary(module)) {
            return;
        }

        // In case libgame.so is already mapped.
        tryApplyPatch(module, "eager");

        final Class<?> activityClass;
        try {
            activityClass = Class.forName(CARROT_ACTIVITY_CLASS, false, classLoader);
        } catch (Throwable throwable) {
            module.log(Log.ERROR, ModuleMain.TAG, "Unable to locate " + CARROT_ACTIVITY_CLASS, throwable);
            return;
        }

        // CarrotFantasy.<clinit> loads liblogger.so and libgame.so.
        try {
            module.hookClassInitializer(activityClass)
                    .setId("carrot2-clinit-prop-count")
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> {
                        Object result = chain.proceed();
                        tryApplyPatch(module, "clinit");
                        return result;
                    });
        } catch (Throwable throwable) {
            module.log(Log.WARN, ModuleMain.TAG, "Unable to hook CarrotFantasy.<clinit>", throwable);
        }

        // Fallback trigger at Activity.onCreate if <clinit> already ran before hook installation.
        try {
            Method onCreate = activityClass.getDeclaredMethod("onCreate", Bundle.class);
            module.hook(onCreate)
                    .setId("carrot2-oncreate-prop-count")
                    .setExceptionMode(XposedInterface.ExceptionMode.PROTECTIVE)
                    .intercept(chain -> {
                        tryApplyPatch(module, "onCreate");
                        return chain.proceed();
                    });
        } catch (Throwable throwable) {
            module.log(Log.WARN, ModuleMain.TAG, "Unable to hook CarrotFantasy.onCreate", throwable);
        }
    }

    private static boolean loadNativeLibrary(XposedModule module) {
        if (NATIVE_LOADED.get()) {
            return true;
        }

        Throwable lastError = null;

        try {
            System.loadLibrary(NATIVE_LIB_NAME);
            NATIVE_LOADED.set(true);
            return true;
        } catch (Throwable throwable) {
            lastError = throwable;
        }

        try {
            ApplicationInfo moduleInfo = module.getModuleApplicationInfo();
            if (moduleInfo != null) {
                if (moduleInfo.nativeLibraryDir != null) {
                    File soFile = new File(moduleInfo.nativeLibraryDir, "lib" + NATIVE_LIB_NAME + ".so");
                    if (soFile.isFile()) {
                        System.load(soFile.getAbsolutePath());
                        NATIVE_LOADED.set(true);
                        return true;
                    }
                }
                if (moduleInfo.sourceDir != null) {
                    String apkSoPath = moduleInfo.sourceDir + "!/lib/arm64-v8a/lib" + NATIVE_LIB_NAME + ".so";
                    System.load(apkSoPath);
                    NATIVE_LOADED.set(true);
                    return true;
                }
            }
        } catch (Throwable throwable) {
            lastError = throwable;
        }

        module.log(Log.ERROR, ModuleMain.TAG, "Unable to load native library " + NATIVE_LIB_NAME, lastError);
        return false;
    }

    private static void tryApplyPatch(XposedModule module, String stage) {
        if (PATCH_APPLIED.get() || !NATIVE_LOADED.get()) {
            return;
        }
        try {
            if (nativeInstall()) {
                PATCH_APPLIED.set(true);
                module.log(Log.INFO, ModuleMain.TAG, "Applied prop count native patch at " + stage);
            }
        } catch (Throwable throwable) {
            module.log(Log.ERROR, ModuleMain.TAG, "Failed to apply prop count native patch at " + stage, throwable);
        }
    }

    private static native boolean nativeInstall();
}
