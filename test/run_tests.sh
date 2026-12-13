#!/bin/sh
# PC 上のテスト（Linux / macOS / WSL）。実機も ROM も要らない。
set -e
cd "$(dirname "$0")/.."
cc -std=c11 -O1 -Wall -Wextra -Werror -Ifirmware/src -o /tmp/musashiripper_test \
   test/test_firmware.c test/fake_cart.c firmware/src/mrp1.c firmware/src/gb.c host/mrp1_client.c
/tmp/musashiripper_test
# チビ（RAM 512 バイトの小さいマイコン用）の設定でも、同じテストを全部通す
cc -std=c11 -O1 -Wall -Wextra -Werror -DMR_CHIBI -Ifirmware/src -o /tmp/musashiripper_test_chibi \
   test/test_firmware.c test/fake_cart.c firmware/src/mrp1.c firmware/src/gb.c host/mrp1_client.c
/tmp/musashiripper_test_chibi
# 消す・保護を変える命令が、ファームのコードに書かれていないこと（地図を消す 04、ブロック 0 の保護を外す 40、
# 消す 80・10・30）。命令の 3 つ目（5555 への書き込み）として出てきたら止める
if grep -nE 'fw\(0x5555, 0x(04|40|80|10|30)\)' firmware/src/*.c; then
  echo "消す・保護を変える命令がファームに入っています"; exit 1
fi
echo "消す・保護を変える命令：ファームに入っていない"
# 基板ファイルの書き間違いだけを調べる（にせの avr-libc。実機の動きは確かめない）
cc -std=c11 -Wall -Wextra -Werror -fsyntax-only -Itest/avr_stub -Ifirmware/src firmware/src/board_cheapdumperjp.c
cc -std=c11 -Wall -Wextra -Werror -fsyntax-only -DMR_CHIBI -Itest/avr_stub -Ifirmware/src firmware/src/board_gbxcart13.c
echo "基板ファイル（CheapDumperJP・GBxCart RW v1.3）：書き間違いなし"
