#!/bin/sh
if [ $(basename $(pwd)) == "The-Forge" ]; then
  python3 Common_3/Tools/ForgeShadingLanguage/server/daemon.py start
else
  echo "ERROR: You must execute the daemon script from The-Forge root directory: ./Common_3/Tools/ForgeShadingLanguage/server/daemon.command"
fi
