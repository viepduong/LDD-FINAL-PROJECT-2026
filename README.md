# LDD_FINAL_PROJECT_2026
# sbpipe - character device driver hoạt động như pipe

Bài tập lớn cuối học phần **Lập trình điều khiển thiết bị** (Học kỳ I, 2026-2027),
Trường Đại học Công Nghệ - ĐHQGHN.

- Sinh viên: Phan Đăng Dương - MSSV 23020797
- Repo: https://github.com/viepduong/LDD-FINAL-PROJECT-2026

`sbpipe` phát triển từ driver `simplebuf` đã học trên lớp. Mỗi thiết bị là một ring buffer
dùng chung giữa nhiều tiến trình đọc và ghi: không byte nào bị mất, bị đọc hai lần hoặc bị
trộn với dữ liệu của tiến trình ghi khác.

## 1. Tính năng

- Module `sbpipe.ko` tạo hai thiết bị `/dev/sbpipe0` và `/dev/sbpipe1`
  (major động, cdev, class và device, node tự tạo và tự xóa).
- Mỗi thiết bị có ring buffer, mutex và wait queue riêng, không dùng chung trạng thái.
- Dung lượng ring buffer là tham số module `capacity` (mặc định 4096 byte, tối thiểu 64).
- `read()`: trả byte cũ nhất trước và xóa khỏi buffer; ngủ khi rỗng nếu còn tiến trình ghi;
  trả 0 khi rỗng và không còn tiến trình ghi.
- `write()`: ghi tối đa số byte còn chỗ; ngủ khi đầy; ghi tối đa 64 byte thì lưu nguyên khối.
- `O_NONBLOCK` trả `-EAGAIN`; signal khi đang ngủ trả `-ERESTARTSYS`;
  con trỏ user sai trả `-EFAULT` và buffer không đổi.
- `poll()` báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống.
- Thiết bị là stream: `open()` gọi `stream_open()` nên `lseek()` trả `ESPIPE`.
- `rmmod` bị từ chối khi còn file đang mở; sau khi đóng hết thì gỡ sạch.

## 2. Yêu cầu môi trường

| Mục | Yêu cầu |
|-----|---------|
| Hệ điều hành | Ubuntu x86-64 (máy ảo), kernel Linux 7.0 |
| CPU | **Tối thiểu 4 vCPU** (không kiểm thử trên máy ảo 1 CPU) |
| Công cụ | `gcc`, `make`, `sparse` (tùy chọn, cho `make C=2`) |
| Kernel headers | `sudo apt install linux-headers-$(uname -r)` |

Thông tin nền tảng đã dùng để kiểm thử:

```
uname -r : 6.8.0-149-generic
nproc    : 4
```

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
├── run_tests.sh          chạy toàn bộ bộ test
├── logs/
│   ├── final_run.log     log lần chạy test cuối cùng
│   └── dmesg_final.txt   dmesg của lần chạy cuối
├── report/               nguồn báo cáo
└── README.md
```

## 4. Biên dịch

```
git clone https://github.com/viepduong/ldd-sbpipe.git
cd ldd-sbpipe/driver
make
```

Kết quả mong đợi: tạo ra `sbpipe.ko`, không có cảnh báo. Kiểm tra thêm:

```
make clean && make W=1     # cảnh báo mức cao
make C=2                   # kiểm tra bằng sparse (nếu đã cài)
modinfo ./sbpipe.ko        # xem tham số capacity và vermagic
```

Nếu `make` báo thiếu `/lib/modules/.../build`, cài kernel headers như ở mục 2 rồi chạy lại.

## 5. Nạp và gỡ module

```
sudo insmod sbpipe.ko                    # capacity mặc định 4096
sudo insmod sbpipe.ko capacity=8192      # hoặc chọn dung lượng khác
grep sbpipe /proc/devices                # major do kernel cấp
ls -l /dev/sbpipe*                       # /dev/sbpipe0 và /dev/sbpipe1
ls /sys/class | grep sbpipe              # class sbpipe
sudo dmesg | tail                        # thông báo của driver
```

Node mặc định có quyền `0600` (root). Khi thử tay bằng người dùng thường:

```
sudo chmod 666 /dev/sbpipe0 /dev/sbpipe1     # chỉ dùng trên máy ảo thí nghiệm
```

Gỡ module:

```
sudo rmmod sbpipe
grep sbpipe /proc/devices        # phải rỗng
ls /sys/class | grep sbpipe      # phải rỗng
ls /dev | grep sbpipe            # phải rỗng
```

`capacity` nhỏ hơn 64 bị từ chối: `insmod` thất bại với lỗi `Invalid parameters`.

## 6. Thử nhanh bằng shell

```
cat /dev/sbpipe0 &                 # reader chờ dữ liệu
echo hello > /dev/sbpipe0          # reader in ra "hello"

exec 3> /dev/sbpipe0               # giữ một writer mở
sudo rmmod sbpipe                  # bị từ chối: Module sbpipe is in use
exec 3>&-                          # đóng writer
sudo rmmod sbpipe                  # thành công

head -c 5000 /dev/zero > /dev/sbpipe0   # ghi nhiều hơn dung lượng: ngủ cho đến khi có reader
```

## 7. Chạy bộ test

Một script duy nhất chạy toàn bộ bộ test và trả về mã thoát 0 khi tất cả đều đạt:

```
cd ldd-sbpipe
sudo ./run_tests.sh
echo $?        # 0 nghĩa là tất cả đạt
```

Script thực hiện theo thứ tự:

1. Build module và các chương trình test.
2. Xóa dmesg, nạp module.
3. Chạy lần lượt các test case, mỗi test có giới hạn thời gian; sau mỗi test quét dmesg tìm
   `Oops`, `BUG`, `WARNING`. Bất kỳ dòng nào xuất hiện đều tính là test không đạt.
4. Chạy stress test nhiều luồng (4 luồng ghi và 4 luồng đọc, 60 giây).
5. Gỡ module và kiểm tra không còn dấu vết (`/proc/devices`, `/sys/class`, `/dev`).
6. Chạy bộ test trên bản driver cố ý lỗi (bỏ lock, ngủ khi giữ lock); bộ test phải **thất bại**
   trên các bản này thì mục kiểm tra mới được tính là đạt.
7. In bảng đạt/không đạt của từng test case.

Chạy rút gọn khi phát triển (stress 10 giây thay vì 60 giây):

```
sudo STRESS_SECONDS=10 ./run_tests.sh
```

Lưu log lần chạy cuối cho báo cáo (giữ nguyên, không chỉnh sửa):

```
sudo ./run_tests.sh 2>&1 | tee logs/final_run.log
sudo dmesg > logs/dmesg_final.txt
```

### Danh sách test case

| Mã | Nội dung |
|----|----------|
| T01 | read có dữ liệu: đúng thứ tự, xóa khỏi buffer |
| T02 | read ngủ khi rỗng và còn tiến trình ghi |
| T03 | read trả 0 khi rỗng và không còn tiến trình ghi |
| T04 | write lưu nhiều byte nhất có thể và trả về số byte đã lưu |
| T05 | write ngủ khi đầy, tỉnh khi reader giải phóng chỗ |
| T06 | write tối đa 64 byte lưu nguyên khối |
| T07 | O_NONBLOCK trả -EAGAIN |
| T08 | signal khi đang ngủ (user thấy EINTR) |
| T09 | con trỏ user sai trả -EFAULT, buffer không đổi |
| T10 | poll |
| T11 | rmmod bị từ chối khi còn file mở |
| T12 | rmmod sạch sau khi đóng hết, nạp/gỡ lặp lại |
| T13 | hai thiết bị độc lập, node tự tạo và tự xóa |
| T14 | lseek trả ESPIPE |
| T15 | tham số capacity và ghi/đọc vòng qua điểm cuối ring |
| S1 | stress 4 ghi + 4 đọc, 60 giây, bản ghi 64 byte tự kiểm chứng |
| S2 | stress kích thước thay đổi, kiểm tổng số byte và histogram |
| M1, M2 | driver lỗi (bỏ lock, ngủ khi giữ lock) phải làm bộ test thất bại |

Chi tiết từng test (yêu cầu, điều kiện ban đầu, các bước, kết quả mong đợi, tiêu chí đạt/không đạt)
nằm trong `tests/TESTCASES.md`.

## 8. Xử lý sự cố

| Hiện tượng | Nguyên nhân thường gặp | Cách xử lý |
|------------|------------------------|------------|
| `make`: không thấy `/lib/modules/.../build` | Thiếu kernel headers | `sudo apt install linux-headers-$(uname -r)` |
| `insmod`: Invalid parameters | `capacity` < 64 hoặc sai kiểu | Dùng `capacity` từ 64 trở lên |
| `insmod`: File exists | Module hoặc class cũ còn sót | `sudo rmmod sbpipe`, kiểm tra `ls /sys/class` |
| `rmmod`: Module sbpipe is in use | Còn file đang mở thiết bị | Đóng file (`exec 3>&-`), kiểm tra `lsmod` |
| `Permission denied` khi mở `/dev/sbpipe0` | Node quyền 0600 | Chạy bằng `sudo` hoặc `chmod 666` trên máy ảo thí nghiệm |
| `cat /dev/sbpipe0` trả về ngay, không có dữ liệu | Chưa có tiến trình ghi nào mở thiết bị (đúng đặc tả: đọc trả 0) | Mở writer trước, ví dụ `exec 3> /dev/sbpipe0` |
| Test treo | Lỗi chặn/đánh thức hoặc driver lỗi M2 | Chờ `timeout` của script; dùng snapshot máy ảo nếu cần |

## 9. Tài liệu tham khảo

- Slide môn học LDD01-LDD05 và LDD_recap (simplebuf, cdev, class/device, copy_to/from_user).
- J. Corbet, A. Rubini, G. Kroah-Hartman, *Linux Device Drivers*, 3rd ed., O'Reilly
  (chương về đồng thời, blocking I/O và poll).
- Tài liệu kernel.org về locking và wait queue.

## 10. Giấy phép

GNU GPL v2, thống nhất với `MODULE_LICENSE("GPL")` của module.
