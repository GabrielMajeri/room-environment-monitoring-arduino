# Note: this file is a SCons script that is executed during the build process.
# It is not a Python module and should not be imported by other scripts.

Import("env")

import ast
import os
import re
import sys

secrets_path = os.path.join(env.subst("$PROJECT_INCLUDE_DIR"), "secrets.hpp")
if not os.path.isfile(secrets_path):
    sys.stderr.write(f"ERROR: {secrets_path} not found; cannot read OTA_PASSWORD.\n")
    env.Exit(1)

with open(secrets_path, "r", encoding="utf-8") as f:
    content = f.read()

match = re.search(
    r'^\s*#\s*define\s+OTA_PASSWORD\s+("(?:[^"\\]|\\.)*")',
    content,
    re.MULTILINE,
)
if not match:
    sys.stderr.write(
        "ERROR: OTA_PASSWORD string literal not found in include/secrets.hpp.\n"
    )
    env.Exit(1)

password = ast.literal_eval(match.group(1))
# Escape '$' so SCons does not treat it as variable interpolation.
env.Append(UPLOADERFLAGS=[f"--auth={password.replace('$', '$$')}"])
