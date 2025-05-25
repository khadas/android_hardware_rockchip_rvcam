package rvcam_prebuilt_library_default

import (
    "android/soong/android"
    "android/soong/cc"
    "fmt"
    "strconv"
    "unsafe"
)

func rvcamPrebuiltLibraryDefault(ctx android.LoadHookContext) {
    type props struct {
        Multilib struct {
            Lib64 struct {
                Srcs []string
            }
        }
    }

    platformVersion := ctx.AConfig().PlatformVersionName()
    platformVersionInt, err := strconv.Atoi(*(*string)(unsafe.Pointer(&platformVersion)))
    if err != nil {
        fmt.Printf("cannot get platformVersion, %q could not be parsed as an integer\n", platformVersion)
        panic(1)
    }

    p := &props{}
    if platformVersionInt >= 15 {
        p.Multilib.Lib64.Srcs = append(p.Multilib.Lib64.Srcs, "vendor/lib64/android_v/librvcam.so")
    } else {
        p.Multilib.Lib64.Srcs = append(p.Multilib.Lib64.Srcs, "vendor/lib64/android_u/librvcam.so")
    }

    ctx.AppendProperties(p)
}

func rvcamPrebuiltLibraryDefaultFactory() android.Module {
    module := cc.DefaultsFactory()
    android.AddLoadHook(module, rvcamPrebuiltLibraryDefault)

    return module
}

func init() {
    android.RegisterModuleType("rvcam_prebuilt_library_default", rvcamPrebuiltLibraryDefaultFactory)
}

