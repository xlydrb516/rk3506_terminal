#!/bin/sh
set -eu

BOARD_IP="${BOARD_IP:-192.168.66.3}"
APP="${APP:-rk3506_terminal}"
REMOTE_DIR="${REMOTE_DIR:-/userdata/rk3506_terminal}"
INIT_SCRIPT="${INIT_SCRIPT:-/etc/init.d/S99rk3506-terminal}"

make clean
make
ssh "root@$BOARD_IP" "$INIT_SCRIPT stop 2>/dev/null || true; mkdir -p '$REMOTE_DIR'"
scp "$APP" "root@$BOARD_IP:$REMOTE_DIR/$APP"
ssh "root@$BOARD_IP" "chmod +x '$REMOTE_DIR/$APP'; $INIT_SCRIPT start 2>/dev/null || ('$REMOTE_DIR/$APP' >'$REMOTE_DIR/rk3506_terminal.log' 2>&1 &)"

echo "Deployed to $BOARD_IP:$REMOTE_DIR/$APP"
echo "Web UI: http://$BOARD_IP:8080/"
