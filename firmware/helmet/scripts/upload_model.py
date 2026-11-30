# PlatformIO custom target: flash the esp-sr model image to the "model"
# partition (offset 0x710000, see esp_sr_16.csv) with esptool.
#
# Usage:  pio run -t uploadmodel   (board must be connected on UPLOAD_PORT)
#
# srmodels.bin is an mmap blob (not a SPIFFS image), so it is written with a
# plain esptool write_flash, NOT with `uploadfs`. The image is pre-copied to
# the ASCII build dir to avoid Windows/Chinese-path encoding issues.
Import("env")

# Kept outside the PlatformIO build dir (which is wiped by clean/rebuild) at an
# ASCII-only path to avoid Windows/Chinese-path encoding issues with esptool.
# Refresh it from wakeword-demo: cp wakeword-demo/build/srmodels/srmodels.bin this.
MODEL_BIN = "C:/Users/ASUS/.platformio/models/srmodels.bin"
MODEL_OFFSET = "0x710000"
FLASH_SIZE = "16MB"
BAUD = 460800


def upload_model(source, target, env):
    import subprocess

    py = env.subst("$PYTHONEXE")
    port = env.subst("$UPLOAD_PORT")
    if not port:
        raise SystemExit("UPLOAD_PORT not set; add 'upload_port = COMx' to platformio.ini")
    cmd = [
        py, "-m", "esptool",
        "--chip", "esp32s3",
        "--port", port,
        "--baud", str(BAUD),
        "write_flash",
        "--flash_size", FLASH_SIZE,
        MODEL_OFFSET, MODEL_BIN,
    ]
    print(" ".join(cmd))
    subprocess.check_call(cmd)


env.AddCustomTarget(
    "uploadmodel",
    None,
    upload_model,
    title="Upload SR models",
    description="Flash srmodels.bin to the model partition @0x710000",
)
