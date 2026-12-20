# BinaryBook

Single-instrument C++20 order book exercise. The starter only checks the toolchain.

## Setup

Extract the entire folder into a new location. In Terminal, change into this folder and run
`bash setup-mac.sh`. This checks Apple Command Line Tools, installs missing CMake
and VS Code via Homebrew if available, prefers an existing editor, initializes local Git,
runs the checks and opens the project. If a manual install opens, complete it and rerun.
For a private GitHub repository, run `bash setup-mac.sh --github` before editing.
This option publishes the initial commit under ameyg24. Sign in to GitHub CLI if prompted.

On Linux run `bash check.sh` with CMake 3.20+ and a C++20 compiler.
For macOS with CMake.app only, rerun setup for checks or add
`/Applications/CMake.app/Contents/bin` to PATH.

## First exercise

1. Declare Side, OrderType and Order in include/Order.hpp. Use integer cents for price.
2. Implement the constructor and fill operation in src/Order.cpp. Decide how to reject invalid requests.
3. Replace the arithmetic smoke check in tests/smoke.cpp with checks against your real Order class.
4. Run `bash check.sh` after each change. In VS Code, use CMake Tools to select Clang and debug book_tests.

| Scenario | Expected state |
| --- | --- |
| Create a buy limit for 100 at 15000 cents | 100 remaining, neither partial nor filled |
| Fill 40 | 60 remaining, partially filled |
| Attempt to fill 61, zero or a negative quantity | Each rejected, still 60 remaining |
| Fill 60 | Filled, 0 remaining, original quantity still 100 |
| Attempt another fill | Rejected, no mutation |
| Invalid initial quantity or nonpositive limit price | Construction rejected |

Keep ID stable and state private. Save matching, networking and profiling for later.
