#!/usr/bin/env bash
# Verificação pós-instalação e pós-resume do caminho de vídeo nativo.
# Pode ser rodado como usuário normal.
set -u

S() { sudo -S -p "" "$@"; }

echo "===== kernel / módulo ====="
uname -r
echo "srcversion carregado: $(S cat /sys/module/i915/srcversion 2>/dev/null || echo 'não carregado')"
echo "srcversion no arquivo: $(S modinfo -F srcversion i915 2>/dev/null || true)"
echo "vermagic: $(S modinfo -F vermagic i915 2>/dev/null || true)"

echo "===== display ====="
S cat /sys/class/graphics/fb0/name 2>/dev/null || true
S cat /sys/class/drm/card1-DSI-1/status 2>/dev/null || true
S cat /sys/class/backlight/intel_backlight/brightness 2>/dev/null || true
S cat /sys/class/backlight/intel_backlight/max_brightness 2>/dev/null || true

echo "===== contadores dmesg ====="
echo "vbt=$(S dmesg 2>/dev/null | grep -c 'VBT claims' || true)"
echo "unclaimed=$(S dmesg 2>/dev/null | grep -c 'Unclaimed read' || true)"
echo "combo_phy=$(S dmesg 2>/dev/null | grep -c 'Combo PHY A HW state changed' || true)"
echo "ufs_io=$(S dmesg 2>/dev/null | grep -c 'I/O error, dev sda' || true)"

echo "===== suspensão ====="
S journalctl -b -k --no-pager 2>/dev/null | grep -E 'PM: suspend entry|PM: suspend exit' | tail -4 || true
for alvo in sleep.target suspend.target; do
  echo "$alvo=$(S systemctl is-enabled "$alvo" 2>&1)"
done

echo "===== tampa / GNOME ====="
S cat /proc/acpi/button/lid/LID0/state 2>/dev/null || true
echo "ac=$(gsettings get org.gnome.settings-daemon.plugins.power sleep-inactive-ac-type 2>/dev/null || true)"
echo "bateria=$(gsettings get org.gnome.settings-daemon.plugins.power sleep-inactive-battery-type 2>/dev/null || true)"
pgrep -a gnome-shell || true
