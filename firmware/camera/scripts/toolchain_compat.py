# 与主头盔工程一致：让 pioarduino 使用已安装的 ESP32-S3 GCC14 工具链。
Import("env")

toolchain_bin = r"C:\Users\ASUS\.platformio\toolchains\xtensa-esp-elf-14.2.0_20260121\bin"
env.PrependENVPath("PATH", toolchain_bin)
