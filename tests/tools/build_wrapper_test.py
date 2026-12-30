"""Exercise the real PowerShell wrapper; replace SDK subprocesses, not path logic."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
POWERSHELL = shutil.which("pwsh")


def quote(value):
    return "'" + str(value).replace("'", "''") + "'"


@unittest.skipUnless(POWERSHELL, "PowerShell is unavailable; native Windows wrapper checks skipped")
class BuildWrapperTests(unittest.TestCase):
    def setUp(self):
        temporary = ROOT / ".local/tests"
        temporary.mkdir(parents=True, exist_ok=True)
        self.directory = tempfile.TemporaryDirectory(dir=temporary)
        self.addCleanup(self.directory.cleanup)
        self.scratch = Path(self.directory.name)
        self.sdk = self.scratch / "sdk"
        sdk_tools = self.sdk / "tools"
        sdk_tools.mkdir(parents=True)
        (sdk_tools / "idf_tools.py").write_text(
            "print('REVIEW_WRAPPER_EXPORT=accepted')\nprint('PATH=%PATH%')\n", encoding="utf-8")
        (sdk_tools / "idf.py").write_text(
            "import json, os, sys\nprint(json.dumps({'arguments': sys.argv[1:], "
            "'tools': os.environ['IDF_TOOLS_PATH'], 'export': os.environ['REVIEW_WRAPPER_EXPORT']}))\n",
            encoding="utf-8")

    def run_wrapper(self, build, tools, defaults=None):
        command = (f"Set-Location -LiteralPath {quote(ROOT)}\n"
                   f"& {quote(ROOT / 'tools/build.ps1')} -Python {quote(sys.executable)} "
                   f"-IdfPath {quote(self.sdk)} -BuildPath {quote(build)} -ToolsPath {quote(tools)}")
        if defaults:
            command += " -ExtraSdkconfigDefaults " + quote(defaults)
        # Set-Location and the process cwd intentionally disagree, as they can
        # in an ordinary interactive PowerShell session.
        return subprocess.run([POWERSHELL, "-NoProfile", "-Command", command], cwd=self.scratch,
                              capture_output=True, text=True, env=os.environ.copy())

    def check_invocation(self, result, build, tools):
        self.assertEqual(result.returncode, 0, result.stderr)
        invocation = json.loads(result.stdout)
        arguments = invocation["arguments"]
        self.assertEqual(Path(arguments[arguments.index("-B") + 1]), build)
        self.assertIn("SDKCONFIG=" + str(build / "sdkconfig"), arguments)
        self.assertEqual(Path(invocation["tools"]), tools)
        self.assertEqual(invocation["export"], "accepted")
        self.assertEqual(arguments[-1], "build")

    def test_relative_paths_follow_the_callers_powershell_directory(self):
        self.check_invocation(self.run_wrapper(".local/review-build", ".local/review-tools"),
                              ROOT / ".local/review-build", ROOT / ".local/review-tools")

    def test_absolute_paths_remain_absolute(self):
        build, tools = self.scratch / "build", self.scratch / "tools"
        self.check_invocation(self.run_wrapper(build, tools), build, tools)

    def test_unsupported_whitespace_is_rejected_before_the_sdk_runs(self):
        result = self.run_wrapper(".local/review invalid", ".local/review-tools")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("whitespace", result.stderr)
        self.assertNotIn('"arguments"', result.stdout)


    def test_developer_defaults_extend_the_product_baseline(self):
        defaults = ROOT / "firmware/sdkconfig.fps-probe"
        result = self.run_wrapper(self.scratch / "build", self.scratch / "tools", defaults)
        self.assertEqual(result.returncode, 0, result.stderr)
        arguments = json.loads(result.stdout)["arguments"]
        expected = "SDKCONFIG_DEFAULTS=" + str(ROOT / "firmware/sdkconfig.defaults") + ";" + str(defaults)
        self.assertIn(expected, arguments)

    def test_missing_developer_defaults_are_rejected(self):
        result = self.run_wrapper(self.scratch / "build", self.scratch / "tools", self.scratch / "missing")
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('"arguments"', result.stdout)


    def test_old_exported_python_environment_does_not_override_selected_tools(self):
        (self.sdk / "tools/idf_tools.py").write_text(
            "import os\n"
            "assert 'IDF_PYTHON_ENV_PATH' not in os.environ, 'inherited SDK Python environment'\n"
            "print('REVIEW_WRAPPER_EXPORT=accepted')\nprint('PATH=%PATH%')\n", encoding="utf-8")
        with patch.dict(os.environ, {"IDF_PYTHON_ENV_PATH": str(self.scratch / "older-sdk-python")}):
            result = self.run_wrapper(self.scratch / "build", self.scratch / "tools")
        self.check_invocation(result, self.scratch / "build", self.scratch / "tools")


if __name__ == "__main__":
    unittest.main()
