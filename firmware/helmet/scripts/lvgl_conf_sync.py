# PlatformIO on this Windows installation corrupts an include path containing
# Chinese characters while compiling dependency C sources.  LVGL also supports
# a configuration file beside its own headers, so copy our tracked configuration
# there before every build instead of relying on PROJECT_DIR/include.
Import("env")

from pathlib import Path
import shutil

project_dir = Path(env.subst("$PROJECT_DIR"))
source = project_dir / "include" / "lv_conf.h"
library = project_dir / ".pio" / "libdeps" / env.subst("$PIOENV") / "lvgl"
target = library / "lv_conf.h"

if library.is_dir() and source.is_file():
    shutil.copyfile(source, target)
