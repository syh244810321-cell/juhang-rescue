# pioarduino 55.3.311 declares a unified GCC 14 package but its Arduino
# builder still calls a target-specific ESP32-S3 binary name. The upstream
# installer fails to unpack GCC 14 on this Windows setup, so point the final
# SCons environment at the verified official unified toolchain in the stable
# PlatformIO toolchains folder.
Import("env")

toolchain_bin = r"C:\Users\ASUS\.platformio\toolchains\xtensa-esp-elf-14.2.0_20260121\bin"
# GCC14 includes target-specific `xtensa-esp32s3-elf-*` launchers in this
# directory. Leave PlatformIO's command names intact so those launchers select
# the correct little-endian S3 backend.
env.PrependENVPath("PATH", toolchain_bin)
