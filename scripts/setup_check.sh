#!/usr/bin/env bash
set -euo pipefail

echo "=== Environment Check (Linux / NVIDIA) ==="
missing=()

if command -v nvidia-smi >/dev/null 2>&1; then
    echo "[OK] nvidia-smi found:"
    nvidia-smi --query-gpu=index,name,pcie.link.gen.current,pcie.link.width.current,memory.total --format=csv
else
    echo "[MISSING] nvidia-smi (NVIDIA driver not installed or not in PATH)"
    missing+=("nvidia-driver")
fi

if command -v nvcc >/dev/null 2>&1; then
    echo "[OK] nvcc: $(nvcc --version | tail -n 1)"
else
    echo "[MISSING] nvcc (CUDA Toolkit)"
    missing+=("nvidia-cuda-toolkit")
fi

for tool in gcc g++ cmake ninja git python3; do
    if command -v "$tool" >/dev/null 2>&1; then
        ver="$("$tool" --version | head -n 1)"
        echo "[OK] $tool: $ver"
    else
        echo "[MISSING] $tool"
        case "$tool" in
            gcc|g++) missing+=("build-essential") ;;
            ninja)   missing+=("ninja-build") ;;
            *)       missing+=("$tool") ;;
        esac
    fi
done

if command -v mbw >/dev/null 2>&1 || command -v sysbench >/dev/null 2>&1; then
    echo "[OK] Memory benchmark tool available (mbw or sysbench)"
else
    echo "[OPTIONAL] Neither mbw nor sysbench found (needed for mem_bandwidth.sh)"
    echo "           Install with: sudo apt install -y sysbench mbw"
fi

if (( ${#missing[@]} > 0 )); then
    # Deduplicate hints
    uniq_pkgs=$(printf "%s\n" "${missing[@]}" | sort -u | tr '\n' ' ')
    echo ""
    echo "Missing required tools. Suggested apt command (Ubuntu/Debian):"
    echo "  sudo apt update && sudo apt install -y ${uniq_pkgs}"
    exit 1
fi

echo ""
echo "All required tools are installed."
