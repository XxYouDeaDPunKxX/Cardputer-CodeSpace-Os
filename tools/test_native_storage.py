"""Replay production NVS error observations without a device or flash erase."""
import os
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
from configure import generate


def main():
    root = Path(__file__).resolve().parents[1]
    compiler = os.environ.get("CXX") or shutil.which("g++")
    if not compiler:
        raise SystemExit("Set CXX to a C++17 host compiler.")
    env = os.environ.copy()
    env["PATH"] = str(Path(compiler).parent) + os.pathsep + env["PATH"]
    parent = root / ".local/tests"
    parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as directory:
        executable = Path(directory) / ("storage.exe" if os.name == "nt" else "storage")
        subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-I", str(root / "tests/native_storage/idf"),
                        "-I", str(root / "firmware/components/csos_core/include"),
                        "-I", str(root / "firmware/components/csos_device/include"),
                        "-I", str(root / "firmware/components/csos_device"),
                        str(root / "tests/native_storage/nvs_test.cpp"),
                        str(root / "firmware/components/csos_device/nvs_blob.cpp"),
                        "-o", str(executable)], check=True, env=env)
        subprocess.run([str(executable)], check=True, env=env)
        fixture = Path(directory)
        config = fixture / 'input.json'
        config.write_text(json.dumps({'codespace_name':'fixture-space',
            'wss_host':'fixture-space-8089.app.github.dev','github_token':'native-fixture-platform',
            'bridge_user':'fixture-user','bridge_password':'fixture-password','cxl_pin':'fixture-pin'}))
        generate(config,fixture)
        for enabled in (0,1):
            (fixture/'sdkconfig.h').write_text('#pragma once\n#define CONFIG_CSOS_PRIVATE_ACCESS_PRESET '+str(enabled)+
                '\n#define CONFIG_CSOS_WSS_HOST "fixture-space-8089.app.github.dev"\n')
            access = fixture / ('access-'+str(enabled)+('.exe' if os.name=='nt' else ''))
            subprocess.run([compiler,'-std=c++17','-Wall','-Wextra','-Werror','-I',str(fixture),
                '-I',str(fixture/'firmware/components/csos_device/include'),
                '-I',str(root/'tests/native_storage/idf'),
                '-I',str(root/'firmware/components/csos_core/include'),
                '-I',str(root/'firmware/components/csos_device/include'),
                '-I',str(root/'firmware/components/csos_device'),
                str(root/'tests/native_storage/access_preset_test.cpp'),
                str(root/'firmware/components/csos_core/access_settings.cpp'),
                str(root/'firmware/components/csos_device/nvs_blob.cpp'),
                str(root/'firmware/components/csos_device/access_nvs.cpp'),'-o',str(access)],check=True,env=env)
            subprocess.run([str(access)],check=True,env=env)
            if not enabled:
                assert b'native-fixture-platform' not in access.read_bytes()


if __name__ == "__main__":
    main()
