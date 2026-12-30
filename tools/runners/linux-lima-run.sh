#!/usr/bin/env bash
# Runs Linux builds & tests (gtk4 or msan) inside the dedicated Lima VM `natui-linux`
# using direct virtiofs repo mount and Xvfb for headless GTK4 widget testing.
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd "${script_dir}/../.." && pwd)"
vm_name="${NATUI_LIMA_VM:-natui-linux}"
mode="${1:-gtk4}"
shift || true

command -v limactl >/dev/null 2>&1 || { echo "limactl not found (brew install lima)" >&2; exit 69; }

if ! limactl list -q | grep -qx "${vm_name}"; then
  echo "linux-lima-run.sh: provisioning Lima VM '${vm_name}'..." >&2
  limactl create --name="${vm_name}" --tty=false "${script_dir}/natui-linux.lima.yaml"
fi

status="$(limactl list --json | python3 -c "
import json, sys
for line in sys.stdin:
    d = json.loads(line)
    if d.get('name') == '${vm_name}':
        print(d.get('status', ''))
")"
if [[ "${status}" != "Running" ]]; then
  echo "linux-lima-run.sh: starting '${vm_name}'..." >&2
  limactl start "${vm_name}"
fi

# Note: store build tree inside VM ext4 (~/.cache/natui-build) for fast incremental I/O while reading source from virtiofs.
case "${mode}" in
  gtk4)
    limactl shell --workdir /workspace/natui "${vm_name}" bash -lc "
      set -euo pipefail
      export CCACHE_DIR=\$HOME/.ccache
      ccache -M 10G >/dev/null 2>&1 || true
      bdir=\$HOME/natui-build/gtk4
      cmake -S /workspace/natui -B \"\$bdir\" -G Ninja \
        -DNATUI_BACKEND=linux_gtk4 \
        -DCMAKE_BUILD_TYPE=Debug \
        -DNATUI_DEVFLOW=ON \
        -DNATUI_BUILD_TESTS=ON \
        -DNATUI_BUILD_XAMLC=ON
      cmake --build \"\$bdir\" -j \"\$(nproc)\"
      xvfb-run -a ctest --test-dir \"\$bdir\" --output-on-failure -j \"\$(nproc)\" $*
    "
    ;;
  msan)
    limactl shell --workdir /workspace/natui "${vm_name}" bash -lc "
      set -euo pipefail
      export CCACHE_DIR=\$HOME/.ccache
      msan_root=\$HOME/.cache/natui-msan-sysroot
      src_tmp=\$HOME/.cache/natui-msan-src

      if [[ ! -f \"\$msan_root/lib/libc++.so\" || ! -f \"\$msan_root/lib/cmake/GTest/GTestConfig.cmake\" || ! -f \"\$msan_root/lib/cmake/pugixml/pugixml-config.cmake\" ]]; then
        echo \"[msan] Building cached MSan sysroot (libc++, libc++abi, GTest, pugixml) into \$msan_root...\"
        unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY
        mkdir -p \"\$msan_root\" \"\$src_tmp\"

        if [[ ! -f \"\$msan_root/lib/libc++.so\" ]]; then
          if [[ ! -d \"\$src_tmp/llvm-project/.git\" ]]; then
            rm -rf \"\$src_tmp/llvm-project\"
            git clone --depth 1 --filter=blob:none --sparse --branch llvmorg-18.1.3 https://github.com/llvm/llvm-project.git \"\$src_tmp/llvm-project\"
          fi
          git -C \"\$src_tmp/llvm-project\" sparse-checkout set runtimes cmake llvm/cmake libcxx libcxxabi third-party
          rm -rf \"\$src_tmp/build-libcxx\"
          cmake -S \"\$src_tmp/llvm-project/runtimes\" -B \"\$src_tmp/build-libcxx\" -G Ninja \
            -DCMAKE_C_COMPILER=clang \
            -DCMAKE_CXX_COMPILER=clang++ \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX=\"\$msan_root\" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF \
            -DLLVM_ENABLE_RUNTIMES='libcxx;libcxxabi' \
            -DLLVM_USE_SANITIZER=MemoryWithOrigins \
            -DLLVM_INCLUDE_TESTS=OFF \
            -DLIBCXX_INCLUDE_TESTS=OFF \
            -DLIBCXXABI_INCLUDE_TESTS=OFF \
            -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
            -DLIBCXX_ENABLE_SHARED=ON \
            -DLIBCXX_ENABLE_STATIC=OFF \
            -DLIBCXX_CXX_ABI=libcxxabi \
            -DLIBCXXABI_USE_LLVM_UNWINDER=OFF \
            -DLIBCXXABI_ENABLE_SHARED=ON \
            -DLIBCXXABI_ENABLE_STATIC=OFF
          cmake --build \"\$src_tmp/build-libcxx\" -j \"\$(nproc)\"
          cmake --install \"\$src_tmp/build-libcxx\"
        fi

        msan_cxxflags=\"-fsanitize=memory -fsanitize-memory-track-origins=2 -nostdinc++ -isystem \$msan_root/include/c++/v1\"
        msan_ldflags=\"-fsanitize=memory -nostdlib++ -L\$msan_root/lib -Wl,-rpath,\$msan_root/lib -lc++ -lc++abi\"

        if [[ ! -f \"\$msan_root/lib/cmake/GTest/GTestConfig.cmake\" ]]; then
          rm -rf \"\$src_tmp/build-gtest\"
          cmake -S /usr/src/googletest -B \"\$src_tmp/build-gtest\" -G Ninja \
            -DCMAKE_C_COMPILER=clang \
            -DCMAKE_CXX_COMPILER=clang++ \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_CXX_STANDARD=23 \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
            -DCMAKE_INSTALL_PREFIX=\"\$msan_root\" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DBUILD_GMOCK=OFF \
            -DCMAKE_CXX_FLAGS=\"\$msan_cxxflags\" \
            -DCMAKE_EXE_LINKER_FLAGS=\"\$msan_ldflags\"
          cmake --build \"\$src_tmp/build-gtest\" -j \"\$(nproc)\"
          cmake --install \"\$src_tmp/build-gtest\"
        fi

        if [[ ! -f \"\$msan_root/lib/cmake/pugixml/pugixml-config.cmake\" ]]; then
          if [[ ! -d \"\$src_tmp/pugixml/.git\" ]]; then
            rm -rf \"\$src_tmp/pugixml\"
            git clone --depth 1 --branch v1.14 https://github.com/zeux/pugixml.git \"\$src_tmp/pugixml\"
          fi
          rm -rf \"\$src_tmp/build-pugixml\"
          cmake -S \"\$src_tmp/pugixml\" -B \"\$src_tmp/build-pugixml\" -G Ninja \
            -DCMAKE_C_COMPILER=clang \
            -DCMAKE_CXX_COMPILER=clang++ \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_CXX_STANDARD=23 \
            -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
            -DCMAKE_INSTALL_PREFIX=\"\$msan_root\" \
            -DCMAKE_INSTALL_LIBDIR=lib \
            -DCMAKE_CXX_FLAGS=\"\$msan_cxxflags\"
          cmake --build \"\$src_tmp/build-pugixml\" -j \"\$(nproc)\"
          cmake --install \"\$src_tmp/build-pugixml\"
        fi
      fi

      bdir=\$HOME/natui-build/msan
      if [[ -f \"\$bdir/CMakeCache.txt\" ]] && ! grep -q \"NATUI_MSAN_SYSROOT_CONFIGURED:BOOL=ON\" \"\$bdir/CMakeCache.txt\"; then
        rm -rf \"\$bdir\"
      fi
      cmake -S /workspace/natui -B \"\$bdir\" -G Ninja \
        -DNATUI_MSAN_SYSROOT_CONFIGURED=ON \
        -DNATUI_BACKEND=headless \
        -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_CXX_SCAN_FOR_MODULES=OFF \
        -DCMAKE_PREFIX_PATH=\"\$msan_root\" \
        -DCMAKE_FIND_ROOT_PATH=\"\$msan_root\" \
        -DCMAKE_CXX_FLAGS=\"-fsanitize=memory -fsanitize-memory-track-origins=2 -nostdinc++ -isystem \$msan_root/include/c++/v1\" \
        -DCMAKE_EXE_LINKER_FLAGS=\"-fsanitize=memory -nostdlib++ -L\$msan_root/lib -Wl,-rpath,\$msan_root/lib -lc++ -lc++abi\" \
        -DCMAKE_SHARED_LINKER_FLAGS=\"-fsanitize=memory -nostdlib++ -L\$msan_root/lib -Wl,-rpath,\$msan_root/lib -lc++ -lc++abi\" \
        -DNATUI_ENABLE_MSAN=ON \
        -DNATUI_DEVFLOW=ON \
        -DNATUI_BUILD_TESTS=ON
      cmake --build \"\$bdir\" -j \"\$(nproc)\"
      ctest --test-dir \"\$bdir\" --output-on-failure -j \"\$(nproc)\" $*
    "
    ;;
  stop)
    limactl stop "${vm_name}"
    ;;
  *)
    echo "usage: linux-lima-run.sh [gtk4|msan|stop] [ctest-args...]" >&2
    exit 64
    ;;
esac
