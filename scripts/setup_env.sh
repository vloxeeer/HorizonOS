#!/usr/bin/env bash
set -euo pipefail

echo "[HorizonOS 2.0.0] Installing build toolchain & ISO/QEMU dependencies..."
sudo apt-get update
sudo apt-get install -y \
    build-essential \
    nasm \
    gcc \
    gcc-multilib \
    binutils \
    grub-pc-bin \
    grub-common \
    xorriso \
    mtools \
    qemu-system-x86

echo "[HorizonOS 2.0.0] Ready! Run: make iso"
