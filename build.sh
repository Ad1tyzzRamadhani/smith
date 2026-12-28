#!/usr/bin/env bash                                   
set -e
                                                      
REPO_URL="https://github.com/Ad1tyzzRamadhani/smith.git"                                                    
WORK_DIR="${WORK_DIR:-$PWD/smithbin}"
CXX_BIN="${CXX:-g++}"

if [ ! -f "$PWD/main.cpp" ]; then
    if [ -d "$WORK_DIR/.git" ]; then
        git -C "$WORK_DIR" pull --ff-only
    else
        git clone --depth 1 "$REPO_URL" "$WORK_DIR"
    fi
    cd "$WORK_DIR"
fi

"$CXX_BIN" -std=c++17 -O2 main.cpp -o smith
chmod +x smith
mv smith "$PREFIX/bin/"
cd
rm -rf "$WORK_DIR"
