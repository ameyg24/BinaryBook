#!/bin/bash
set -eu
cd "$(dirname "$0")"
[[ $(uname -s) == Darwin ]] || { echo 'On Linux run bash check.sh'; exit 1; }
export PATH="/opt/homebrew/bin:/usr/local/bin:/Applications/CMake.app/Contents/bin:/Applications/Visual Studio Code.app/Contents/Resources/app/bin:$PATH"
if ! xcode-select -p >/dev/null 2>&1 || ! xcrun --find clang++ >/dev/null 2>&1; then
  xcode-select --install || true
  echo "Finish installing Apple's Command Line Tools, then rerun this command."
  exit 1
fi
export CXX="$(xcrun --find clang++)"
"$CXX" --version
if ! command -v cmake >/dev/null; then
  if command -v brew >/dev/null; then brew install cmake
  else
    echo "Install the macOS CMake app in Applications, then rerun setup."
    open https://cmake.org/download/
    exit 1
  fi
fi
if [[ ! -e .git ]]; then git init -b main; fi
bash check.sh
if ! command -v code >/dev/null && [[ ! -d /Applications/CLion.app ]]; then
  if command -v brew >/dev/null; then brew install --cask visual-studio-code
  else
    echo "Install VS Code in Applications, then rerun setup."
    open https://code.visualstudio.com/download
    exit 1
  fi
fi
if command -v code >/dev/null; then
  for ext in ms-vscode.cpptools ms-vscode.cmake-tools; do
    code --install-extension "$ext" || echo "Install $ext in VS Code."
  done
  code .
else
  open -a CLion .
fi
if [[ ${1:-} == --github ]]; then
  if ! command -v gh >/dev/null; then
    if command -v brew >/dev/null; then brew install gh
    else echo "Install GitHub CLI from https://cli.github.com and rerun with --github"; exit 1; fi
  fi
  gh auth status || gh auth login --web --hostname github.com --git-protocol https
  [[ $(gh api user --jq .login) == ameyg24 ]] || { echo 'Switch to ameyg24 first.'; exit 1; }
  if git remote get-url origin >/dev/null 2>&1; then echo "Existing origin left unchanged."; exit 0; fi
  if ! git rev-parse --verify HEAD >/dev/null 2>&1; then
    git add -- .gitignore .vscode/settings.json .vscode/extensions.json CMakeLists.txt README.md check.sh setup-mac.sh include/{Order,OrderBook,Trade}.hpp src/{Order,OrderBook,main}.cpp tests/smoke.cpp
    git -c user.name=ameyg24 -c user.email=203478822+ameyg24@users.noreply.github.com commit -m 'Set up C++20 BinaryBook starter and smoke tests'
  fi
  gh repo create ameyg24/BinaryBook --private --source=. --remote=origin --push
fi
