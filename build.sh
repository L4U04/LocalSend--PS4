#!/usr/bin/env bash
set -euo pipefail

if [ -z "${OO_PS4_TOOLCHAIN:-}" ]; then
  if [ -d "$HOME/OpenOrbis-PS4-Toolchain" ]; then
    export OO_PS4_TOOLCHAIN="$HOME/OpenOrbis-PS4-Toolchain"
  elif [ -d "/opt/OpenOrbis-PS4-Toolchain" ]; then
    export OO_PS4_TOOLCHAIN="/opt/OpenOrbis-PS4-Toolchain"
  else
    echo "ERRO: OO_PS4_TOOLCHAIN nao definido."
    echo "Defina: export OO_PS4_TOOLCHAIN=/caminho/OpenOrbis-PS4-Toolchain"
    exit 1
  fi
fi

export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1

if [ -d "./deps/openssl11/usr/lib/x86_64-linux-gnu" ]; then
  export LD_LIBRARY_PATH="./deps/openssl11/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
fi

make "$@"
