package com.lrfp.carrots;

import android.util.Log;

import io.github.libxposed.api.XposedModule;
import io.github.libxposed.api.XposedModuleInterface;

public final class ModuleMain extends XposedModule {
    static final String TAG = "CarrotPurifiers";
    private static final String TARGET_CARROT2 = "com.carrot.iceworld";

    @Override
    public void onPackageReady(XposedModuleInterface.PackageReadyParam param) {
        if (!TARGET_CARROT2.equals(param.getPackageName())) {
            return;
        }

        Carrot2AdHook.install(this, param.getClassLoader());
        Carrot2PropCountHook.install(this, param.getClassLoader());
        log(Log.INFO, TAG, "Loaded in " + TARGET_CARROT2);
    }
}
