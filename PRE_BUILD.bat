@echo off
SETLOCAL

REM Change active working directory in case we run script for outside of TheForge
cd /D "%~dp0"

echo.
echo Initializing Git LFS...
git lfs install
if %ERRORLEVEL% NEQ 0 (
    echo.
    echo #####################################################################
    echo #                                                                   #
    echo #                         PRE_BUILD FAILED!                         #
    echo #                                                                   #
    echo #       It looks like Git LFS isn't installed, or it can't be       #
    echo #    initialized for some reason. You can download Git LFS here:    #
    echo #                                                                   #
    echo #                    https://git-lfs.github.com/                    #
    echo #                                                                   #
    echo #####################################################################
    echo.
    PAUSE
    exit /b 1
)

git lfs fetch
git lfs checkout

echo.
echo Updating submodule remotes from .gitmodules...
git submodule sync --recursive
if %ERRORLEVEL% NEQ 0 (
    echo.
    echo #####################################################################
    echo #                                                                   #
    echo #                         PRE_BUILD FAILED!                         #
    echo #                                                                   #
    echo #             "git submodule sync --recursive" failed.              #
    echo #     Unable to update submodule remote URLs from .gitmodules.      #
    echo #                                                                   #
    echo #####################################################################
    echo.
    PAUSE
    exit /b 2
)

echo.
echo Syncing submodules...
echo You might only have access to Art. This is okay if you're only building for Windows.
echo.

git submodule update --init --recursive --remote "Art"
if %ERRORLEVEL% NEQ 0 (
    echo.
    echo #####################################################################
    echo #                                                                   #
    echo #                         PRE_BUILD FAILED!                         #
    echo #                                                                   #
    echo #   Failed to sync the Art submodule. This is a public submodule,   #
    echo #           and you should have been given access to it.            #
    echo #                                                                   #
    echo #####################################################################
    echo.
    PAUSE
    exit /b 3
)

git submodule update --init --recursive --remote "Documents"
git submodule update --init --recursive --remote "Jenkins"
git submodule update --init --recursive --remote "Middleware_3/PixelPuzzle"
git submodule update --init --recursive --remote "PS4"
git submodule update --init --recursive --remote "Switch"
git submodule update --init --recursive --remote "Xbox"
git submodule update --init --recursive --remote "Prospero"
git submodule update --init --recursive --remote "Common_3/Graphics/ThirdParty/PrivateNvidia"
git submodule update --init --recursive --remote "Common_3/OS/ThirdParty/PrivateOculus/ovr_sdk_mobile"

echo.
echo PRE_BUILD complete.

REM Success, just sleep for 5 seconds to give people the chance to see the messages above
TIMEOUT 5
echo.

exit /b 0

ENDLOCAL