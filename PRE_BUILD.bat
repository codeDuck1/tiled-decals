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

set Art_Source_Path="./Art_Source_3"

if exist "%Art_Source_Path%" (
	echo Syncing art source
	set GIT_TRACE=2
	set GIT_CURL_VERBOSE=3
	git submodule update --init --recursive --remote "Art_Source_3"
	cd Art_Source_3
	cd AssetPipeline
	if defined SCE_ORBIS_SDK_DIR if defined SCE_PROSPERO_SDK_DIR if defined GXDKLATEST set DO_ALL=1
	if defined DO_ALL (
		call asset_pipeline_all.bat
	) else (
		call asset_pipeline.bat	
	)
	cd ../../
) else (
    echo Folder does not exist.
	echo.
    echo #####################################################################
    echo #                                                                   #
    echo #                       PRE_BUILD FAILED!                           #
    echo #                                                                   #
    echo #                    Art Source not found                           #
    echo #           and you should have been given access to it.            #
    echo #                                                                   #
    echo #####################################################################
    echo.
    PAUSE
    exit /b 3
)


git submodule update --init --recursive --remote "Documents"
git submodule update --init --recursive --remote "Jenkins"
git submodule update --init --recursive --remote "PS4"
git submodule update --init --recursive --remote "Switch"
git submodule update --init --recursive --remote "Xbox"
git submodule update --init --recursive --remote "Prospero"
git submodule update --init --recursive --remote "Common_3/Graphics/ThirdParty/PrivateNvidia"
git submodule update --init --recursive --remote "Common_3/OS/ThirdParty/PrivateOculus/ovr_openxr"

echo.
echo PRE_BUILD complete.

REM Success, just sleep for 5 seconds to give people the chance to see the messages above
TIMEOUT 5
echo.

exit /b 0

ENDLOCAL