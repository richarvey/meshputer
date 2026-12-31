# Espressif's AAC encoder and decoder come compiled, without a manifest for PlatformIO. See lib_deps for the download
Import("env")
import os

lib = os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), env.subst("$PIOENV"), "esp_audio_codec")
env.Append(
    CPPPATH=[os.path.join(lib, "include"), os.path.join(lib, "include", "encoder"), os.path.join(lib, "include", "decoder")],
    LIBPATH=[os.path.join(lib, "lib", "esp32s3")],
    LIBS=["esp_audio_codec"],
)
