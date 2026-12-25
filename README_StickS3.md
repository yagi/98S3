# 98S3 for M5StickS3

[98S3](https://github.com/mochimochi-man/98S3) 1.3.0（mochimochi-man 作、ESP32-S3 用 PC-9801 エミュレータ、MIT）を M5StickS3 で動くようにしたもの。元からの変更は `git diff e65e02d` で見られる。

## 元との違い

- 画面 240×135：全体を 216×135 に縮小。側面ボタンの長押しで 1:1 表示（文字カーソルを追って動く）に切り替え
- microSD の代わりに、本体フラッシュの約 6.2MB をディスク置き場に使う（1.2MB のフロッピーで最大 5 枚）
- キーボードとマウスは Bluetooth（BLE）だけ。USB-C は書き込みと PC との接続に使う
- 音は内蔵スピーカー（ES8311）
- 弦楽器音源の録音データ 4MB は、8MB に収まらず元でも使われていないので外した

## ボタン

| | 動作中 | メニュー |
|---|---|---|
| 正面 短押し | リターン | 決定・次の値 |
| 正面 長押し | メニューを開く | 上へ |
| 側面 短押し | スペース | 下へ |
| 側面 長押し | 全体 ⇔ 1:1 | 戻る |

## 書き込み

書き込むと、本体に入っている今のファームとデータ（本や読み位置など）はすべて消える。

1. 左側面の電源ボタンを約 2 秒押し、内部の緑の LED が点滅したら離す（書き込みモード）。
2. 今の中身を残すなら、先に `esptool --chip esp32s3 read_flash 0 0x800000 backup.bin` で控えを取る。同じ手順で `backup.bin` を書けば元に戻る。
3. `esptool --chip esp32s3 write_flash 0x0 98S3-StickS3.bin`。Chrome か Edge なら https://espressif.github.io/esptool-js/ でも、アドレス 0x0 に同じファイルを書ける。
4. 電源ボタンを短く押して再起動する。

付属の FreeDOS(98) は最初の起動で FDD1 に入る。エミュレータだけを更新してディスクを残すなら、`build_sticks3/pc98s3.bin` を 0x10000 に書く。

## ディスクの入れ替え

メニューの Flash Disk Reader で PC から USB ドライブとして見える。`.HDM` `.D88` `.FDI` `.NFD` `.NHD` などを置き、PC 側で取り出してから正面ボタンで戻る。

## ビルド

ESP-IDF v5.5 で `bash build.sh sticks3`（`build_sticks3/` にできる）。必要な部品（tinyusb 0.21.0、usb_host_hid 1.3.0）は `components/` に同梱した。レジストリに触らないなら `IDF_COMPONENT_MANAGER=0` を付ける。0x0 に書く 1 ファイルのイメージは `bash make_sticks3_image.sh build_sticks3 out.bin 元ファイル=FREEDOS.HDM` で作る。

## 他の機種へ

機種ごとの部分は `main/board_pins.h`（配線）、`main/board_sticks3.cpp`（電源・コーデック・ボタン）、`main/disk_flash.cpp`（フラッシュのディスク）、`main/lcd_spi.cpp`（パネル）、`sdkconfig.defaults.*` にある。カードスロットのある機種は `BRD_FLASH_DISK` を定義しなければ元の microSD のまま動く。
