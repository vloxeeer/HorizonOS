#!/usr/bin/env bash
# ============================================================================
# HorizonOS v1.0 "Aurora" — scripts/setup_env.sh
# Автоматическая установка зависимостей для сборки HorizonOS
# ============================================================================
# Поддерживаемые системы: Ubuntu/Debian (включая WSL2 на Windows).
# Для macOS и чистого Windows — см. README (Фаза 6): там Docker/WSL2.
#
# Что устанавливается:
#   build-essential  — gcc, make, binutils (ld, objdump)
#   gcc-multilib     — поддержка -m32 (32-битные библиотеки для хоста;
#                      для freestanding-ядра нужны только заголовки,
#                      но без multilib gcc -m32 может ругаться на libc)
#   nasm             — ассемблер для boot/*.asm (синтаксис NASM)
#   xorriso         — создание ISO-образов (grub-mkrescue зависит от него)
#   grub-pc-bin      — GRUB2 для BIOS (grub-mkrescue, модули i386-pc)
#   grub2-common     — общие файлы GRUB2
#   mtools           — mcopy/mformat (grub-mkrescue создаёт FAT-образ
#                      для El Torito без mtools не соберётся)
#   qemu-system-x86  — QEMU для запуска HorizonOS (make run)
#   dosfstools       — mkfs.fat (нужен grub-mkrescue для EFI-образов)
#
# Использование:
#   chmod +x scripts/setup_env.sh
#   ./scripts/setup_env.sh
# После установки: make iso && make run
# ============================================================================

set -euo pipefail

# --- Цвета для вывода ---
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m' # No Color

echo -e "${GREEN}=== HorizonOS: установка зависимостей ===${NC}"

# --- Проверка: Debian/Ubuntu? ---
if [[ ! -f /etc/os-release ]]; then
    echo -e "${RED}Не удалось определить ОС (/etc/os-release отсутствует).${NC}"
    echo "HorizonOS собирается на Linux (Ubuntu/Debian/WSL2). См. README, Фаза 6."
    exit 1
fi

# shellcheck disable=SC1091
source /etc/os-release
echo "Обнаружено: $PRETTY_NAME"

case "$ID" in
    ubuntu|debian|linuxmint|pop|elementary|zorin|kali|raspbian)
        echo "Пакетный менеджер: apt"
        ;;
    *)
        echo -e "${YELLOW}Предупреждение: $ID не тестировался. Пробуем apt...${NC}"
        ;;
esac

# --- Обновление списка пакетов ---
echo -e "${YELLOW}Обновление списка пакетов (apt update)...${NC}"
sudo apt update

# --- Установка пакетов ---
echo -e "${YELLOW}Установка пакетов сборки...${NC}"
sudo apt install -y \
    build-essential \
    gcc-multilib \
    nasm \
    xorriso \
    grub-pc-bin \
    grub2-common \
    mtools \
    qemu-system-x86 \
    dosfstools \
    git

# --- Проверка установки ---
echo ""
echo -e "${GREEN}=== Проверка установленных инструментов ===${NC}"
for tool in gcc make nasm xorriso grub-mkrescue qemu-system-i386 ld; do
    if command -v "$tool" >/dev/null 2>&1; then
        version=$("$tool" --version 2>/dev/null | head -n1 || echo "установлен")
        echo -e "  ${GREEN}✓${NC} $tool — $version"
    else
        echo -e "  ${RED}✗${NC} $tool — НЕ НАЙДЕН"
    fi
done

# --- Проверка поддержки -m32 ---
echo ""
echo -e "${GREEN}=== Проверка поддержки -m32 ===${NC}"
if echo 'int main(void){return 0;}' | gcc -m32 -x c - -o /tmp/horizon_m32_test 2>/dev/null; then
    echo -e "  ${GREEN}✓${NC} gcc -m32 работает"
    rm -f /tmp/horizon_m32_test
else
    echo -e "  ${YELLOW}!${NC} gcc -m32 не работает — установите gcc-multilib:"
    echo "    sudo apt install gcc-multilib"
fi

echo ""
echo -e "${GREEN}=== Готово! ===${NC}"
echo "Теперь соберите HorizonOS:"
echo "  make iso     # собрать HorizonOS.iso"
echo "  make run     # запустить в QEMU"
echo ""
echo "Или в Oracle VM VirtualBox: подключите HorizonOS.iso как CD-ROM."
echo "Подробная инструкция — README (Фаза 6)."
