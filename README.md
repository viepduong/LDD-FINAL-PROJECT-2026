<div align="center">

# 🔧 sbpipe

**Character device driver hoạt động như pipe**<br>
Bài tập lớn cuối học phần *Lập trình điều khiển thiết bị* · Học kỳ I, 2026-2027<br>
Trường Đại học Công Nghệ - ĐHQGHN

![Kernel](https://img.shields.io/badge/kernel-5.15.163--edu-0969da?logo=linux&logoColor=white)
![Language](https://img.shields.io/badge/language-C-00599C?logo=c&logoColor=white)
![Platform](https://img.shields.io/badge/platform-QEMU%20x86--64-f97316?logo=qemu&logoColor=white)
![License](https://img.shields.io/badge/license-GPL--2.0-2ea44f)
![Status](https://img.shields.io/badge/status-in%20development-eab308)

</div>

**LDD FINAL PROJECT 2026**

- 👤 Sinh viên: Phan Đăng Dương - MSSV 23020797
- 📦 Repo: https://github.com/viepduong/LDD-FINAL-PROJECT-2026

`sbpipe` phát triển từ driver `simplebuf` đã học trên lớp. Mỗi thiết bị là một ring buffer
dùng chung giữa nhiều tiến trình đọc và ghi: không byte nào bị mất, bị đọc hai lần hoặc bị
trộn với dữ liệu của tiến trình ghi khác.

> [!IMPORTANT]
> Quy trình làm việc: **biên dịch trên máy chủ (Ubuntu 6.8) → gửi `.ko` bằng `scp` → `insmod` và chạy test bên trong guest QEMU (kernel 5.15.163-edu)**.
> Guest không có kernel headers và không có trình biên dịch.

## Mục lục

1. [Tính năng](#1-tính-năng)
2. [Môi trường](#2-môi-trường)
3. [Cấu trúc thư mục](#3-cấu-trúc-thư-mục)
4. [Biên dịch (trên máy chủ)](#4-biên-dịch-trên-máy-chủ)
5. [Khởi động guest QEMU](#5-khởi-động-guest-qemu)
6. [Gửi file vào guest](#6-gửi-file-vào-guest)
7. [Nạp và gỡ module (trong guest)](#7-nạp-và-gỡ-module-trong-guest)
8. [Thử nhanh bằng shell](#8-thử-nhanh-bằng-shell)
9. [Chạy bộ test](#9-chạy-bộ-test)
10. [Xử lý sự cố](#10-xử-lý-sự-cố)
11. [Tài liệu tham khảo](#11-tài-liệu-tham-khảo)
12. [Giấy phép](#12-giấy-phép)

## 1. Tính năng

- 🧩 Module `sbpipe.ko` tạo hai thiết bị `/dev/sbpipe0` và `/dev/sbpipe1`
  (major động, cdev, class và device, node tự tạo và tự xóa).
- 🔒 Mỗi thiết bị có ring buffer, mutex và wait queue riêng, không dùng chung trạng thái.
- ⚙️ Dung lượng ring buffer là tham số module `capacity` (mặc định 4096 byte, tối thiểu 64).
- 📖 `read()`: trả byte cũ nhất trước và xóa khỏi buffer; ngủ khi rỗng nếu còn tiến trình ghi;
  trả 0 khi rỗng và không còn tiến trình ghi.
- ✍️ `write()`: ghi tối đa số byte còn chỗ; ngủ khi đầy; ghi tối đa 64 byte thì lưu nguyên khối.
- 🚦 `O_NONBLOCK` trả `-EAGAIN`; signal khi đang ngủ trả `-ERESTARTSYS`;
  con trỏ user sai trả `-EFAULT` và buffer không đổi.
- 📡 `poll()` báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống.
- ➡️ Thiết bị là stream: `open()` gọi `stream_open()` nên `lseek()` trả `ESPIPE`.
- 🧹 `rmmod` bị từ chối khi còn file đang mở; sau khi đóng hết thì gỡ sạch.

## 2. Môi trường

| | Máy chủ (biên dịch) | Guest QEMU (nạp và kiểm thử) |
|---|---|---|
| Hệ điều hành | Ubuntu x86-64, tên máy `qemu-virtual-machine` | Ubuntu rootfs, tên máy `uetsys` |
| Kernel | 6.8.0-149-generic | **5.15.163-edu** (tự build từ `~/linux-5.15.163`) |
| CPU | 4 vCPU | **4 CPU** (`-smp 4`, không kiểm thử trên máy ảo 1 CPU) |
| RAM | | 2048 MB (`-m 2048`) |
| Công cụ | `gcc` 11.4, `make`, `qemu-system-x86_64`, `sparse` (tùy chọn) | `insmod`, `rmmod`, `dmesg`, `sshd` |

Thông tin nền tảng đã dùng để kiểm thử (chạy **bên trong guest**):

```
uname -r : 5.15.163-edu
nproc    : 4
```

Kernel guest đã bật các tính năng gỡ lỗi, kiểm tra bằng `zcat /proc/config.gz | grep -E ...`:

```diff
+ CONFIG_PROVE_LOCKING=y        # lockdep: bắt lỗi khóa, deadlock
+ CONFIG_LOCKDEP=y
+ CONFIG_KASAN=y                # bắt truy cập bộ nhớ sai
+ CONFIG_DEBUG_ATOMIC_SLEEP=y   # bắt ngủ trong ngữ cảnh không được ngủ
+ CONFIG_DEBUG_MUTEXES=y
+ CONFIG_DEBUG_SPINLOCK=y
```

> [!NOTE]
> `CONFIG_MODULES=y`, `CONFIG_MODVERSIONS` không bật. Module chỉ cần khớp chuỗi `vermagic` với kernel guest.

## 3. Cấu trúc thư mục

```
.
├── driver/
│   ├── sbpipe.c          mã nguồn driver
│   └── Makefile          Kbuild của module
├── tests/
│   ├── common.h          hàm dùng chung của các test
│   ├── t01_*.c ...       các test case T01-T15
│   ├── stress.c          stress test S1, S2
│   └── TESTCASES.md      mô tả từng test case
├── run_tests.sh          chạy toàn bộ bộ test (trong guest)
├── logs/
│   ├── final_run.log     log lần chạy test cuối cùng
│   └── dmesg_final.txt   dmesg của lần chạy cuối
├── report/               nguồn báo cáo
└── README.md
```

## 4. Biên dịch (trên máy chủ)

```bash
git clone https://github.com/viepduong/LDD-FINAL-PROJECT-2026.git
cd LDD-FINAL-PROJECT-2026/driver
make
```

`Makefile` dùng `KDIR` mặc định là cây kernel của guest: `$(HOME)/linux-5.15.163`.
Nếu cây kernel ở chỗ khác:

```bash
make KDIR=/đường/dẫn/tới/linux-5.15.163
```

Kết quả mong đợi: tạo ra `sbpipe.ko`, không có cảnh báo. Kiểm tra thêm:

```bash
make clean && make W=1     # cảnh báo mức cao
make C=2                   # kiểm tra bằng sparse (nếu đã cài)
modinfo ./sbpipe.ko | grep -E 'vermagic|parm'
```

> [!TIP]
> Dòng `vermagic` phải bắt đầu bằng `5.15.163-edu`, khớp với `uname -r` trong guest.
> Nếu không khớp, `insmod` sẽ báo `Invalid module format`.

Các chương trình test cũng biên dịch trên máy chủ, liên kết tĩnh để chạy được trong guest:

```bash
gcc -static -pthread -Wall -Wextra -o tests/bin/<tên_test> tests/<tên_test>.c
```

## 5. Khởi động guest QEMU

Chạy trên máy chủ:

```bash
qemu-system-x86_64 \
  -m 2048 -smp 4 \
  -kernel ~/linux-5.15.163/arch/x86/boot/bzImage \
  -drive file=~/rootfs.img,format=raw,if=virtio \
  -append "root=/dev/vda rw console=ttyS0" \
  -device virtio-net,netdev=n1 \
  -netdev user,id=n1,hostfwd=tcp::2222-:22 \
  -nographic
```

| Tham số | Ý nghĩa |
|---|---|
| `-smp 4` | 4 CPU cho guest (cần cho kiểm thử race) |
| `-kernel .../bzImage` | kernel 5.15.163-edu tự build, đã bật lockdep, KASAN |
| `-drive file=~/rootfs.img` | hệ thống file gốc của guest |
| `hostfwd=tcp::2222-:22` | cổng 2222 của máy chủ chuyển tới SSH (cổng 22) của guest |
| `-nographic` | chạy trong terminal, console là `ttyS0` |

Thoát QEMU: nhấn `Ctrl+A` rồi `X`.

> [!TIP]
> Nếu máy chủ có `/dev/kvm` (kiểm tra bằng `ls -l /dev/kvm`), thêm `-enable-kvm` để guest chạy nhanh hơn.
> Kernel bật KASAN và lockdep chạy khá chậm, đặc biệt khi chạy stress test.

## 6. Gửi file vào guest

Chạy trên máy chủ, khi guest đang chạy:

```bash
# module
scp -P 2222 driver/sbpipe.ko student@localhost:~/

# chương trình test và script
scp -P 2222 -r tests/bin run_tests.sh student@localhost:~/
```

Đăng nhập vào guest:

```bash
ssh -p 2222 student@localhost
```

## 7. Nạp và gỡ module (trong guest)

```bash
sudo insmod sbpipe.ko                    # capacity mặc định 4096
sudo insmod sbpipe.ko capacity=8192      # hoặc chọn dung lượng khác
grep sbpipe /proc/devices                # major do kernel cấp
ls -l /dev/sbpipe*                       # /dev/sbpipe0 và /dev/sbpipe1
ls /sys/class | grep sbpipe              # class sbpipe
sudo dmesg | tail                        # thông báo của driver
```

Node mặc định có quyền `0600` (root). Khi thử tay bằng người dùng thường:

```bash
sudo chmod 666 /dev/sbpipe0 /dev/sbpipe1
```

> [!WARNING]
> Chỉ dùng `chmod 666` trên máy ảo thí nghiệm.

Gỡ module:

```bash
sudo rmmod sbpipe
grep sbpipe /proc/devices        # phải rỗng
ls /sys/class | grep sbpipe      # phải rỗng
ls /dev | grep sbpipe            # phải rỗng
```

`capacity` nhỏ hơn 64 bị từ chối: `insmod` thất bại với lỗi `Invalid parameters`.

## 8. Thử nhanh bằng shell

```bash
cat /dev/sbpipe0 &                 # reader chờ dữ liệu
echo hello > /dev/sbpipe0          # reader in ra "hello"

exec 3> /dev/sbpipe0               # giữ một writer mở
sudo rmmod sbpipe                  # bị từ chối: Module sbpipe is in use
exec 3>&-                          # đóng writer
sudo rmmod sbpipe                  # thành công

head -c 5000 /dev/zero > /dev/sbpipe0   # ghi nhiều hơn dung lượng: ngủ cho đến khi có reader
```

Kết quả mong đợi của việc gỡ module:

```diff
- rmmod khi còn file mở:      bị từ chối (Module sbpipe is in use)
+ rmmod sau khi đóng hết file: thành công, không còn dấu vết
```

## 9. Chạy bộ test

Một script duy nhất chạy toàn bộ bộ test và trả về mã thoát 0 khi tất cả đều đạt.
Chạy **bên trong guest**, sau khi đã gửi file ở mục 6:

```bash
sudo ./run_tests.sh
echo $?        # 0 nghĩa là tất cả đạt
```

Script thực hiện theo thứ tự:

1. Kiểm tra đã có `sbpipe.ko` và các chương trình test (biên dịch sẵn trên máy chủ, vì guest không có trình biên dịch).
2. Xóa dmesg, nạp module.
3. Chạy lần lượt các test case, mỗi test có giới hạn thời gian; sau mỗi test quét dmesg tìm
   `Oops`, `BUG`, `WARNING`, `KASAN`, `lockdep`. Bất kỳ dòng nào xuất hiện đều tính là test không đạt.
4. Chạy stress test nhiều luồng (4 luồng ghi và 4 luồng đọc, 60 giây).
5. Gỡ module và kiểm tra không còn dấu vết (`/proc/devices`, `/sys/class`, `/dev`).
6. Chạy bộ test trên bản driver cố ý lỗi (bỏ lock, ngủ khi giữ lock); bộ test phải **thất bại**
   trên các bản này thì mục kiểm tra mới được tính là đạt.
7. In bảng đạt/không đạt của từng test case.

Chạy rút gọn khi phát triển (stress 10 giây thay vì 60 giây):

```bash
sudo STRESS_SECONDS=10 ./run_tests.sh
```

Lưu log lần chạy cuối cho báo cáo (giữ nguyên, không chỉnh sửa). Trong guest:

```bash
sudo ./run_tests.sh 2>&1 | tee final_run.log
sudo dmesg > dmesg_final.txt
```

Rồi lấy về máy chủ (chạy trên máy chủ):

```bash
scp -P 2222 student@localhost:~/final_run.log student@localhost:~/dmesg_final.txt logs/
```

> [!WARNING]
> Bản driver lỗi M2 (ngủ khi giữ lock) có thể làm test treo. Script dùng `timeout` để dừng test.
> Nếu guest vẫn treo, thoát QEMU bằng `Ctrl+A` rồi `X` và khởi động lại.

### Danh sách test case

| Mã | Nhóm | Nội dung |
|----|------|----------|
| T01 | 📖 read | read có dữ liệu: đúng thứ tự, xóa khỏi buffer |
| T02 | 📖 read | read ngủ khi rỗng và còn tiến trình ghi |
| T03 | 📖 read | read trả 0 khi rỗng và không còn tiến trình ghi |
| T04 | ✍️ write | write lưu nhiều byte nhất có thể và trả về số byte đã lưu |
| T05 | ✍️ write | write ngủ khi đầy, tỉnh khi reader giải phóng chỗ |
| T06 | ✍️ write | write tối đa 64 byte lưu nguyên khối |
| T07 | 🚦 lỗi | O_NONBLOCK trả -EAGAIN |
| T08 | 🚦 lỗi | signal khi đang ngủ (user thấy EINTR) |
| T09 | 🚦 lỗi | con trỏ user sai trả -EFAULT, buffer không đổi |
| T10 | 📡 poll | poll |
| T11 | 🧹 rmmod | rmmod bị từ chối khi còn file mở |
| T12 | 🧹 rmmod | rmmod sạch sau khi đóng hết, nạp/gỡ lặp lại |
| T13 | 🧩 cấu trúc | hai thiết bị độc lập, node tự tạo và tự xóa |
| T14 | 🧩 cấu trúc | lseek trả ESPIPE |
| T15 | 🧩 cấu trúc | tham số capacity và ghi/đọc vòng qua điểm cuối ring |
| S1 | 🔥 stress | 4 ghi + 4 đọc, 60 giây, bản ghi 64 byte tự kiểm chứng |
| S2 | 🔥 stress | kích thước thay đổi, kiểm tổng số byte và histogram |
| M1, M2 | 🧪 đột biến | driver lỗi (bỏ lock, ngủ khi giữ lock) phải làm bộ test thất bại |

Chi tiết từng test (yêu cầu, điều kiện ban đầu, các bước, kết quả mong đợi, tiêu chí đạt/không đạt)
nằm trong `tests/TESTCASES.md`.

## 10. Xử lý sự cố

| Hiện tượng | Nguyên nhân thường gặp | Cách xử lý |
|------------|------------------------|------------|
| `make`: không tìm thấy `KDIR` | `KDIR` sai | Trỏ `KDIR` tới `~/linux-5.15.163` (cây kernel đã build) |
| `insmod`: Invalid module format | `vermagic` không khớp kernel guest | Build lại đúng `KDIR`; so `modinfo sbpipe.ko \| grep vermagic` với `uname -r` trong guest |
| `scp`/`ssh`: Connection refused ở cổng 2222 | Guest chưa chạy hoặc chưa chuyển cổng | Khởi động QEMU với `hostfwd=tcp::2222-:22`, chờ guest khởi động xong |
| `insmod`: Invalid parameters | `capacity` < 64 hoặc sai kiểu | Dùng `capacity` từ 64 trở lên |
| `insmod`: File exists | Module hoặc class cũ còn sót | `sudo rmmod sbpipe`, kiểm tra `ls /sys/class` |
| `rmmod`: Module sbpipe is in use | Còn file đang mở thiết bị | Đóng file (`exec 3>&-`), kiểm tra `lsmod` |
| `Permission denied` khi mở `/dev/sbpipe0` | Node quyền 0600 | Chạy bằng `sudo` hoặc `chmod 666` trên máy ảo thí nghiệm |
| `cat /dev/sbpipe0` trả về ngay, không có dữ liệu | Chưa có tiến trình ghi nào mở thiết bị (đúng đặc tả: đọc trả 0) | Mở writer trước, ví dụ `exec 3> /dev/sbpipe0` |
| dmesg có `KASAN` hoặc `lockdep` | Lỗi bộ nhớ hoặc lỗi khóa trong driver | Đọc stack trace trong dmesg, tìm dòng mã của `sbpipe` đầu tiên |
| Test treo | Lỗi chặn/đánh thức hoặc driver lỗi M2 | Chờ `timeout` của script; khởi động lại guest nếu cần |

## 11. Tài liệu tham khảo

- Slide môn học LDD01-LDD05 và LDD_recap (simplebuf, cdev, class/device, copy_to/from_user).
- J. Corbet, A. Rubini, G. Kroah-Hartman, *Linux Device Drivers*, 3rd ed., O'Reilly
  (chương về đồng thời, blocking I/O và poll).
- Tài liệu kernel.org về locking và wait queue.

## 12. Giấy phép

GNU GPL v2, thống nhất với `MODULE_LICENSE("GPL")` của module.
