# Hypatia

A lightweight C++20 notepad app for Linux Mint, built with Qt 6 Widgets.

## Build and run

Install the compiler and Qt development packages:

```bash
sudo apt update
sudo apt install build-essential cmake qt6-base-dev
```

Build and launch:

```bash
cmake -S . -B build
cmake --build build
./build/hypatia
```

## Features

- Multiple tabs with open, save, and save as
- Find and replace, including replace all, case sensitivity, and exact word options
- Permanent line numbers and visual breakpoints
- Word wrap toggle, saved between launches
- Split view with synchronized document clones and movable tabs
- Drag and drop local files onto either pane
- Prompts before closing tabs with unsaved edits
