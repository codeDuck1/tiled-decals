#!/bin/bash
set -e

# No pause equivalent built into bash apparently
function pause() {
    read -s -p "Press any key to continue . . ."
    echo ""
}

# Change active working directory in case we run script for outside of TheForge
cd "$(dirname "$0")"

echo ""
echo "Initializing Git LFS..."
set +e
    git lfs install
    gitLfsInstallResult=$?
set -e
if [ $gitLfsInstallResult -ne 0 ]
then
    echo ""
    echo "#####################################################################"
    echo "#                                                                   #"
    echo "#                         PRE_BUILD FAILED!                         #"
    echo "#                                                                   #"
    echo "#       It looks like Git LFS isn't installed, or it can't be       #"
    echo "#    initialized for some reason. You can download Git LFS here:    #"
    echo "#                                                                   #"
    echo "#                    https://git-lfs.github.com/                    #"
    echo "#                                                                   #"
    echo "#####################################################################"
    echo ""
    pause
    exit 1
fi

git lfs fetch
git lfs checkout

echo ""
echo "Updating submodule remotes from .gitmodules..."
set +e
    git submodule sync --recursive
    gitSubmoduleSyncResult=$?
set -e
if [ $gitSubmoduleSyncResult -ne 0 ]
then
    echo ""
    echo "#####################################################################"
    echo "#                                                                   #"
    echo "#                         PRE_BUILD FAILED!                         #"
    echo "#                                                                   #"
    echo "#             \"git submodule sync --recursive\" failed.              #"
    echo "#     Unable to update submodule remote URLs from .gitmodules.      #"
    echo "#                                                                   #"
    echo "#####################################################################"
    echo ""
    pause
    exit 2
fi

echo ""
echo "Syncing submodules..."
echo "You might only have access to Art."
echo ""

set +e
    git submodule update --init --recursive --remote "Art"
    gitSubmoduleUpdateArtResult=$?
set -e
if [ $gitSubmoduleUpdateArtResult -ne 0 ]
then
    echo ""
    echo "#####################################################################"
    echo "#                                                                   #"
    echo "#                         PRE_BUILD FAILED!                         #"
    echo "#                                                                   #"
    echo "#   Failed to sync the Art submodule. This is a public submodule,   #"
    echo "#           and you should have been given access to it.            #"
    echo "#                                                                   #"
    echo "#####################################################################"
    echo ""
    pause
    exit 3
fi

# If any of these submodules are inaccessible, its not necessarily fatal
set +e 
    git submodule update --init --recursive --remote "Documents"
    git submodule update --init --recursive --remote "Jenkins"
    git submodule update --init --recursive --remote "Middleware_3/PixelPuzzle"
    git submodule update --init --recursive --remote "PS4"
    git submodule update --init --recursive --remote "Switch" 
    git submodule update --init --recursive --remote "Xbox"
    git submodule update --init --recursive --remote "Prospero"
    git submodule update --init --recursive --remote "Common_3/Graphics/ThirdParty/PrivateNvidia"
    git submodule update --init --recursive --remote "Common_3/OS/ThirdParty/OpenSource/ovr_sdk_mobile"
set -e

echo ""
echo "PRE_BUILD complete."
echo ""

read -s -n 5 -p "Waiting for 5 seconds, press any key to skip...\n"
echo ""

exit 0
