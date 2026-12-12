<div align="center">

# 🔧 sbpipe

**Character device driver hoạt động như pipe**<br>
Bài tập lớn cuối học phần *Lập trình điều khiển thiết bị* · Học kỳ I, 2026-2027<br>
Trường Đại học Công Nghệ - ĐHQGHN

![Kernel](https://img.shields.io/badge/kernel-5.15.163--edu-0969da?logo=linux&logoColor=white)
![Language](https://img.shields.io/badge/language-C-00599C?logo=c&logoColor=white)
![Platform](https://img.shields.io/badge/platform-QEMU%20x86--64-f97316?logo=qemu&logoColor=white)
![License](https://img.shields.io/badge/license-GPL--2.0-2ea44f)
![Status](https://img.shields.io/badge/status-hoàn%20thành-2ea44f)

</div>

**LDD FINAL PROJECT 2026**

- 👤 Sinh viên: Phan Đăng Dương - MSSV 23020797
- 📦 Repo: https://github.com/viepduong/LDD-FINAL-PROJECT-2026
- 🏷️ Bản nộp: tag `v2` (xem mục 13 nếu có tag mới hơn)

`sbpipe` phát triển từ driver `simplebuf` đã học trên lớp. Mỗi thiết bị là một ring buffer
dùng chung giữa nhiều tiến trình đọc và ghi: không byte nào bị mất, bị đọc hai lần hoặc bị
trộn với dữ liệu của tiến trình ghi khác.

> [!IMPORTANT]
> Quy trình làm việc: **biên dịch trên máy chủ (Ubuntu 6.8) → gửi `.ko` bằng `scp` → `insmod` và chạy test bên trong guest QEMU (kernel 5.15.163-edu)**.
> Guest không có kernel headers và không có trình biên dịch, nên các chương trình test cũng được biên dịch tĩnh trên máy chủ.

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
10. [Kiểm thử đột biến (mutation testing)](#10-kiểm-thử-đột-biến-mutation-testing)
11. [Xử lý sự cố](#11-xử-lý-sự-cố)
12. [Tài liệu tham khảo](#12-tài-liệu-tham-khảo)
13. [Kết quả và giấy phép](#13-kết-quả-và-giấy-phép)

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
- 📡 `poll()` báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống, `POLLHUP` khi rỗng và không còn writer.
- ➡️ Thiết bị là stream: `open()` gọi `stream_open()` nên `lseek()`, `pread()`, `pwrite()` trả `ESPIPE`.
- 🧹 `rmmod` bị từ chối khi còn file mở; sau khi đóng hết thì gỡ sạch.

## 2. Môi trường

| | Máy chủ (biên dịch) | Guest QEMU (nạp và kiểm thử) |
|---|---|---|
| Hệ điều hành | Ubuntu x86-64, tên máy `qemu-virtual-machine` | Ubuntu rootfs, tên máy `uetsys` |
| Kernel | 6.8.0-149-generic | **5.15.163-edu** (tự build từ `~/linux-5.15.163`) |
| CPU | 4 vCPU (Intel Core i5-12500H) | **4 CPU** (`-smp 4`, không kiểm thử trên máy ảo 1 CPU) |
| RAM | | 2048 MB (`-m 2048`) |
| Công cụ | `gcc` 11.4.0, `make`, `qemu-system-x86_64`, `sparse` (tùy chọn) | `insmod`, `rmmod`, `dmesg`, `sshd` |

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
```

> [!NOTE]
> `CONFIG_MODULES=y`, `CONFIG_MODVERSIONS` không bật. Module chỉ cần khớp chuỗi `vermagic` với kernel guest.
> Guest chạy không có KVM, nên kernel bật KASAN và lockdep chạy khá chậm.

## 3. Cấu trúc thư mục

```
.
├── driver/
│   ├── sbpipe.c            mã nguồn driver
│   └── Makefile            Kbuild của module
├── tests/
│   ├── common.h            hàm dùng chung của các test (CHECK, thread, tiện ích)
│   ├── t01_*.c ... t15_*.c các test case T01-T15
│   ├── s1_stress.c         stress S1: 4 ghi + 4 đọc, bản ghi tự kiểm chứng
│   ├── s2_stress_sizes.c   stress S2: kích thước ngẫu nhiên, kiểm tổng và histogram
│   └── TESTCASES.md        mô tả từng test case (mẫu của đề)
├── run_tests.sh            chạy toàn bộ bộ test (trong guest, cần root)
├── logs/
│   ├── final_run.log       log lần chạy test cuối cùng (không chỉnh sửa)
│   ├── dmesg_final.txt     dmesg của lần chạy cuối (không chỉnh sửa)
│   ├── *_mutant_*.log      log chạy các bản driver cố ý lỗi (mục 10)
│   └── m2_*                bằng chứng khóa chết của mutant M2 (ngăn xếp, dòng mã)
├── report/                 nguồn và bản PDF của báo cáo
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

Các chương trình test cũng biên dịch trên máy chủ, liên kết tĩnh để chạy được trong guest.
Từ thư mục gốc của repo:

```bash
mkdir -p tests/bin
for f in tests/t[0-9][0-9]_*.c tests/s[0-9]_*.c; do
  b=$(basename "$f" .c)
  gcc -Wall -Wextra -O2 -static -pthread -o "tests/bin/${b%%_*}" "$f"
done
ls tests/bin        # t01 ... t15, s1, s2
```

> [!CAUTION]
> Không chạy `run_tests.sh` trên máy chủ: script nạp module vào kernel đang chạy. Chỉ chạy trong guest.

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

## 6. Gửi file vào guest

Chạy trên máy chủ, từ thư mục gốc của repo, khi guest đang chạy:

```bash
scp -P 2222 driver/sbpipe.ko tests/bin/* run_tests.sh student@localhost:~/
```

Mọi file nằm chung một thư mục trong guest. Script nhận cả hai cách bố trí: thư mục phẳng như trên,
hoặc cây thư mục của repo (`driver/sbpipe.ko`, `tests/bin/*`).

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
cat /sys/module/sbpipe/parameters/capacity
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

`capacity` nhỏ hơn 64 bị từ chối: `insmod` thất bại với lỗi `Invalid parameters`
và `dmesg` có dòng `sbpipe: capacity must be >= 64`.

## 8. Thử nhanh bằng shell

```bash
cat /dev/sbpipe0 &                 # reader chờ dữ liệu... (xem lưu ý bên dưới)
echo hello > /dev/sbpipe0          # reader in ra "hello"

exec 3> /dev/sbpipe0               # giữ một writer mở
sudo rmmod sbpipe                  # bị từ chối: Module sbpipe is in use
exec 3>&-                          # đóng writer
sudo rmmod sbpipe                  # thành công

head -c 5000 /dev/zero > /dev/sbpipe0   # ghi nhiều hơn dung lượng: ngủ cho đến khi có reader
```

> [!NOTE]
> `cat /dev/sbpipe0 &` đứng một mình sẽ kết thúc ngay (đọc trả 0) vì chưa có writer nào mở thiết bị.
> Để reader chờ, mở writer trước: `exec 3> /dev/sbpipe0`, rồi chạy `cat`.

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
echo $?        # 0: tất cả đạt, 1: có test FAIL, 2: lỗi môi trường
```

Script thực hiện theo thứ tự:

1. Kiểm tra quyền root, tìm `sbpipe.ko` và các chương trình test (biên dịch sẵn trên máy chủ).
2. Với mỗi test: nạp lại module nếu đang thiếu, xóa dmesg (`dmesg -C`), chạy test với `timeout`.
3. Sau mỗi test, ghi dmesg vào file `DMESG_OUT` và quét các mẫu
   `Oops`, `BUG`, `WARNING`, `lockdep`, `KASAN`, `Call Trace`, `general protection`, `hung task`,
   `possible circular`, `inconsistent lock state`, `sleeping function`. Xuất hiện dòng nào thì test tính là không đạt.
4. Chạy T01-T15, rồi stress S1 (4 ghi + 4 đọc) và S2 (kích thước ngẫu nhiên).
5. Gỡ module và kiểm tra không còn dấu vết (`/proc/devices`, `/sys/class/sbpipe`, `/dev/sbpipe*`, dmesg).
6. In bảng đạt/không đạt của từng test và dòng tổng kết.

Biến môi trường:

| Biến | Mặc định | Ý nghĩa |
|---|---|---|
| `STRESS_SECONDS` | 60 | thời gian chạy của S1 (giây) |
| `S2_SECONDS` | 30 | thời gian chạy của S2 (giây) |
| `DMESG_OUT` | `<thư mục script>/dmesg_last_run.txt` | nơi ghi dmesg của cả lần chạy |

Chạy rút gọn khi phát triển (stress 10 giây thay vì 60 và 30 giây):

```bash
sudo STRESS_SECONDS=10 S2_SECONDS=10 ./run_tests.sh
```

Lưu log lần chạy cuối cho báo cáo (giữ nguyên, không chỉnh sửa). Trong guest:

```bash
sudo DMESG_OUT=$HOME/dmesg_final.txt ./run_tests.sh 2>&1 | tee final_run.log
```

Rồi lấy về máy chủ (chạy trên máy chủ):

```bash
scp -P 2222 student@localhost:~/final_run.log student@localhost:~/dmesg_final.txt logs/
```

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
| T14 | 🧩 cấu trúc | lseek, pread, pwrite trả ESPIPE |
| T15 | 🧩 cấu trúc | tham số capacity và ghi/đọc vòng qua điểm cuối ring |
| S1 | 🔥 stress | 4 ghi + 4 đọc trên `/dev/sbpipe0`, bản ghi 64 byte tự kiểm chứng (magic, seq, checksum) |
| S2 | 🔥 stress | 4 ghi + 4 đọc trên `/dev/sbpipe1`, kích thước 1..300, kiểm tổng số byte và histogram |

Chi tiết từng test (yêu cầu, điều kiện ban đầu, các bước, kết quả mong đợi, tiêu chí đạt/không đạt, mutant)
nằm trong `tests/TESTCASES.md`.

## 10. Kiểm thử đột biến (mutation testing)

Mỗi test đều đã được kiểm chứng bằng một bản driver cố ý lỗi (mutant): test phải **thất bại** trên bản lỗi
và **đạt** trên bản đúng. Các mutant **không** nằm trong `run_tests.sh`; log của từng mutant nằm trong
`logs/*_mutant_*.log`, mô tả mutant nằm ở mục "Mutant" của từng test trong `tests/TESTCASES.md`.

Hai mutant về đồng thời dùng cho stress test:

| Mutant | Cách tạo | Kết quả mong đợi |
|---|---|---|
| M1: bỏ lock | thêm `#define mutex_lock(l) do { } while (0)` (và tương tự cho `mutex_unlock`, `mutex_lock_interruptible`) sau dòng `#include` cuối của `sbpipe.c` | S1 báo sai checksum, đọc hai lần, mất bản ghi, sai thứ tự |
| M2: ngủ khi giữ lock | trong `sb_read`, bỏ `mutex_unlock` trước `wait_event_interruptible` và bỏ `mutex_lock_interruptible` sau đó (chỉ unlock khi trả `-ERESTARTSYS`) | khóa chết: S1 không đọc được bản ghi nào, các thread kẹt ở `mutex_lock_interruptible` |

Quy trình chạy một mutant:

```bash
# máy chủ: sửa driver/sbpipe.c, rồi
cd driver && make && md5sum sbpipe.ko
scp -P 2222 sbpipe.ko student@localhost:~/

# guest
sudo rmmod sbpipe; sudo insmod sbpipe.ko; md5sum sbpipe.ko      # md5 phải khớp máy chủ
sudo ./s1                                                       # hoặc test đang kiểm chứng

# máy chủ: khôi phục
git checkout -- driver/sbpipe.c && git diff      # git diff phải rỗng
```

Với M2, bằng chứng nằm ở `logs/m2_stacks.txt` (ngăn xếp từng thread từ `/proc/<pid>/task/*/stack`)
và `logs/m2_gdb_lines.txt` (đổi offset sang dòng mã bằng `gdb -batch -ex "list *(sb_read+0x...)" sbpipe.ko`).

> [!WARNING]
> Mutant T12 (bỏ `unregister_chrdev_region`) làm rò rỉ major trong kernel guest. Phải **khởi động lại guest**
> sau khi chạy mutant này. Mutant M2 có thể để lại thread treo: đợi test hết hạn rồi `rmmod`, hoặc khởi động lại guest.

## 11. Xử lý sự cố

| Hiện tượng | Nguyên nhân thường gặp | Cách xử lý |
|------------|------------------------|------------|
| `make`: không tìm thấy `KDIR` | `KDIR` sai | Trỏ `KDIR` tới `~/linux-5.15.163` (cây kernel đã build) |
| `insmod`: Invalid module format | `vermagic` không khớp kernel guest | Build lại đúng `KDIR`; so `modinfo sbpipe.ko \| grep vermagic` với `uname -r` trong guest |
| `scp`/`ssh`: Connection refused ở cổng 2222 | Guest chưa chạy hoặc chưa chuyển cổng | Khởi động QEMU với `hostfwd=tcp::2222-:22`, chờ guest khởi động xong |
| `insmod`: Invalid parameters | `capacity` < 64 hoặc sai kiểu | Dùng `capacity` từ 64 trở lên |
| `insmod`: File exists | Module hoặc class cũ còn sót | `sudo rmmod sbpipe`, kiểm tra `ls /sys/class` |
| `insmod`: Device or resource busy | Major cũ còn rò rỉ sau mutant, hoặc mã khởi tạo lỗi | Khởi động lại guest; xem `dmesg` |
| `rmmod`: Module sbpipe is in use | Còn file đang mở thiết bị | Đóng file (`exec 3>&-`), kiểm tra `lsmod` |
| `Permission denied` khi mở `/dev/sbpipe0` | Node quyền 0600 | Chạy bằng `sudo` hoặc `chmod 666` trên máy ảo thí nghiệm |
| `cat /dev/sbpipe0` trả về ngay, không có dữ liệu | Chưa có tiến trình ghi nào mở thiết bị (đúng đặc tả: đọc trả 0) | Mở writer trước, ví dụ `exec 3> /dev/sbpipe0` |
| dmesg có `KASAN` hoặc `lockdep` | Lỗi bộ nhớ hoặc lỗi khóa trong driver | Đọc stack trace trong dmesg, tìm dòng mã của `sbpipe` đầu tiên |
| Test treo | Lỗi chặn/đánh thức hoặc driver lỗi M2 | Chờ `timeout` của script; xem `/proc/<pid>/task/*/stack`; khởi động lại guest nếu cần |
| Kết quả test thay đổi sau khi sửa driver | Guest còn chạy `.ko` cũ | So `md5sum sbpipe.ko` giữa máy chủ và guest, `rmmod` rồi `insmod` lại |

## 12. Tài liệu tham khảo

- Slide môn học LDD01-LDD05 và LDD_recap (simplebuf, cdev, class/device, copy_to/from_user).
- J. Corbet, A. Rubini, G. Kroah-Hartman, *Linux Device Drivers*, 3rd ed., O'Reilly
  (chương về đồng thời, blocking I/O và poll; ví dụ `scullpipe`).
- Tài liệu kernel.org về locking và wait queue.

## 13. Kết quả và giấy phép

Lần chạy cuối (`logs/final_run.log`, `logs/dmesg_final.txt`): trên guest khởi động mới, kernel
5.15.163-edu có KASAN và lockdep, `STRESS_SECONDS=60` và `S2_SECONDS=30`, toàn bộ 17 test đạt,
các kiểm tra sau `rmmod` đạt, `exit=0`, và dmesg không có dòng `Oops`, `BUG`, `WARNING`, `lockdep`, `KASAN`.

Giấy phép: GNU GPL v2, thống nhất với `MODULE_LICENSE("GPL")` của module.
