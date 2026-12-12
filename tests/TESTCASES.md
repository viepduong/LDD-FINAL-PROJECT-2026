# Mô tả test case — sbpipe

Quy ước chung: mỗi test là một chương trình C trong `tests/`, chạy trong guest với quyền root sau khi nạp `sbpipe.ko`. Mã thoát 0 là đạt, 1 là có kiểm tra FAIL, 2 là lỗi môi trường (ví dụ không mở được thiết bị). Mỗi test có `alarm()` giới hạn thời gian; quá hạn thì tính là không đạt. Mọi test đều bắt đầu bằng `drain(0)` để thiết bị `/dev/sbpipe0` rỗng.

## T01 — read khi có dữ liệu

| Mục | Nội dung |
|---|---|
| Mã số | T01 (`tests/t01_read_data.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 1: `read()`, tình huống "có dữ liệu" phải trả về tối đa số byte yêu cầu, byte cũ nhất trước, và xóa chúng khỏi buffer |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp với capacity mặc định. `/dev/sbpipe0` rỗng (`drain(0)`). Một fd đọc (`O_RDONLY`) và một fd ghi (`O_WRONLY`) cùng mở trên `/dev/sbpipe0`; fd ghi được giữ mở suốt test nên thiết bị luôn còn một tiến trình ghi |
| Các bước | 1. `write(wfd, "ABCDEFGH", 8)`.<br>2. `read(rfd, buf, 3)`.<br>3. `read(rfd, buf, 100)` (đọc blocking).<br>4. Đặt `O_NONBLOCK` cho fd đọc, rồi `read(rfd, buf, sizeof buf)` |
| Kết quả mong đợi | 1. Trả về 8.<br>2. Trả về 3, nội dung "ABC".<br>3. Trả về 5 (số byte đang có, không chờ đủ 100), nội dung "DEFGH".<br>4. Trả về -1 với `errno == EAGAIN` (buffer rỗng, còn tiến trình ghi) |
| Tiêu chí đạt | Cả 6 kiểm tra `CHECK` đều PASS, in `failures=0`, mã thoát 0, trong vòng 10 giây |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 giây (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: bỏ dòng `count -= n` trong `sb_read`. Kết quả: 3 FAIL (số byte và nội dung của bước 3, và `EAGAIN` của bước 4), mã thoát 1. Log: `logs/t01_mutant_count_dec.log`. Sau khi hoàn nguyên driver: 6 PASS, mã thoát 0 |
| Ghi chú | Bước 4 chứng minh dữ liệu đã đọc bị xóa khỏi buffer. Hành vi `O_NONBLOCK` ở các tình huống khác được kiểm bởi T07. |

## T02 — read ngủ khi buffer rỗng và còn tiến trình ghi

| Mục | Nội dung |
|---|---|
| Mã số | T02 (`tests/t02_read_blocks.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 2: `read()`, tình huống "buffer rỗng, vẫn còn tiến trình ghi đang mở thiết bị" phải ngủ cho đến khi có dữ liệu |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc (blocking) và fd ghi cùng mở trên `/dev/sbpipe0`, fd ghi giữ mở suốt test. Một thread được tạo để thực hiện `read` |
| Các bước | 1. Thread gọi `read(rfd, buf, 16)` trên thiết bị rỗng.<br>2. Luồng chính chờ 300 ms, kiểm tra thread chưa trả về.<br>3. Luồng chính `write(wfd, "xyz", 3)`.<br>4. Chờ thread kết thúc tối đa 5 s.<br>5. Kiểm giá trị trả về và nội dung đã đọc |
| Kết quả mong đợi | 1. Sau 300 ms thread vẫn đang chặn trong `read`.<br>2. `write` trả về 3.<br>3. Thread kết thúc trong 5 s.<br>4. `read` trả về 3.<br>5. Nội dung đọc được là "xyz" |
| Tiêu chí đạt | Cả 5 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), kể cả khi thread không tỉnh dậy trong 5 s, hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng M3: bỏ `wake_up_interruptible(&d->rq)` trong `sb_write`. Kết quả: thread không tỉnh dậy nên FAIL ở kiểm tra "tỉnh dậy trong vòng 5 s", mã thoát 1. Log: `logs/t02_mutant_no_wakeup.log`. Hoàn nguyên driver: 5 PASS, mã thoát 0 |
| Ghi chú | Mở fd ghi trước khi tạo thread; nếu không `read` trả 0 (hết file) ngay, đó là hành vi của T03. |

## T03 — read trả 0 khi buffer rỗng và không còn tiến trình ghi

| Mục | Nội dung |
|---|---|
| Mã số | T03 (`tests/t03_read_eof.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 3: `read()`, tình huống "buffer rỗng, không còn tiến trình ghi nào mở" phải trả về 0 (hết file) |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp, `writers` bằng 0. Mỗi tình huống bắt đầu bằng `drain(0)` và tự mở, đóng fd của mình |
| Các bước | (a) Chỉ mở fd đọc trên `/dev/sbpipe0`, không có writer nào; `read(rfd, buf, 16)`.<br>(b) Mở fd đọc và fd ghi; thread gọi `read` (blocking) và ngủ; chờ 300 ms; luồng chính đóng fd ghi (writer cuối); chờ thread kết thúc tối đa 5 s.<br>(c) Mở fd đọc và fd ghi; `write(wfd, "ABC", 3)`; đóng fd ghi; `read(rfd, buf, 16)`; `read(rfd, buf, 16)` lần nữa |
| Kết quả mong đợi | (a) `read` trả về 0 ngay, không ngủ.<br>(b) Sau 300 ms thread vẫn đang ngủ; sau khi writer cuối đóng, thread tỉnh dậy trong 5 s và `read` trả về 0.<br>(c) Lần đọc đầu trả về 3 byte "ABC" (còn dữ liệu thì vẫn trả dù hết writer); lần đọc thứ hai trả về 0 |
| Tiêu chí đạt | Cả 8 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng M5: bỏ `writers--` (cùng điều kiện `FMODE_WRITE`) trong `sb_release`. Kết quả: reader không tỉnh dậy nên FAIL ở kiểm tra "tỉnh dậy trong vòng 5 s" của (b), mã thoát 1. Log: `logs/t03_mutant_no_writers_dec.log`. Hoàn nguyên driver: 8 PASS, mã thoát 0 |
| Ghi chú | Cần nạp lại module trước khi chạy mutant để `writers` bắt đầu từ 0. Tình huống (c) kiểm tra điểm thiết kế #4: hết writer mà còn dữ liệu thì `read` vẫn trả dữ liệu. |

## T04 — write lưu nhiều byte nhất có thể và trả về số byte đã lưu

| Mục | Nội dung |
|---|---|
| Mã số | T04 (`tests/t04_write_partial.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 4: `write()`, tình huống "còn chỗ trống" phải lưu nhiều byte nhất có thể và trả về số byte đã lưu |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi cùng mở trên `/dev/sbpipe0`. Dung lượng `cap` lấy từ `get_cap()` (không dùng số cố định) |
| Các bước | 1. Làm đầy buffer, chỉ chừa 10 byte trống (`fill_to(wfd, cap - 10)`).<br>2. Chuẩn bị 200 byte nối tiếp mẫu `pat(cap - 10 + i)`.<br>3. Ghi 200 byte bằng fd blocking: `write(wfd, big, 200)`; đo thời gian thực hiện.<br>4. Đặt `O_NONBLOCK` cho fd ghi, ghi thêm 1 byte.<br>5. Đọc ra toàn bộ buffer bằng fd đọc, kiểm tra nội dung |
| Kết quả mong đợi | 1. Ghi được đúng `cap - 10` byte.<br>2. `write` trả về 10 (số chỗ trống còn lại, không phải 200).<br>3. `write` trả về ngay, thời gian dưới 300 ms.<br>4. Trả về -1 với `errno == EAGAIN` (buffer đã đầy đúng bằng `cap`).<br>5. `read` trả về `cap` byte; nội dung là mẫu liên tục `pat(0)` đến `pat(cap - 1)`, tức 10 byte được lưu thêm là 10 byte đầu của dữ liệu ghi |
| Tiêu chí đạt | Cả 6 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: `sb_write` trả về `count` thay vì số byte đã lưu. Kết quả: FAIL ở kiểm tra giá trị trả về của `write` (trả 200 thay vì 10), mã thoát 1. Log: `logs/t04_mutant_write_ret_count.log`. Hoàn nguyên driver: 6 PASS, mã thoát 0 |
| Ghi chú | `write` > 64 byte được phép ghi một phần. Luật nguyên khối cho `write` ≤ 64 byte được kiểm bởi T06. |

## T05 — write ngủ khi buffer đầy, tỉnh khi reader giải phóng chỗ

| Mục | Nội dung |
|---|---|
| Mã số | T05 (`tests/t05_write_blocks.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 5: `write()`, tình huống "buffer đầy" phải ngủ cho đến khi tiến trình đọc giải phóng chỗ |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi (blocking) cùng mở trên `/dev/sbpipe0`. Dung lượng `cap` lấy từ `get_cap()` |
| Các bước | 1. Làm đầy buffer bằng mẫu `pat(0) .. pat(cap - 1)` (`fill_to(wfd, cap)`).<br>2. Một thread gọi `write(wfd, buf, 40)` với 40 byte nối tiếp mẫu (`pat(cap) .. pat(cap + 39)`); luồng chính chờ 300 ms, kiểm tra thread chưa trả về.<br>3. Luồng chính đọc 100 byte bằng fd đọc để giải phóng chỗ.<br>4. Chờ thread kết thúc tối đa 5 s, kiểm tra giá trị trả về.<br>5. Đọc phần còn lại của buffer, kiểm tra số byte và thứ tự |
| Kết quả mong đợi | 1. Buffer đầy đúng `cap` byte.<br>2. Sau 300 ms thread vẫn đang ngủ trong `write`.<br>3. `read` trả về 100 byte, nội dung `pat(0) .. pat(99)` (cũ nhất đọc trước).<br>4. Thread tỉnh dậy trong 5 s, `write` trả về 40.<br>5. Phần còn lại dài `cap - 60` byte, nội dung liên tục `pat(100) .. pat(cap + 39)`: 40 byte của writer nằm đúng sau dữ liệu cũ |
| Tiêu chí đạt | Cả 8 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: bỏ `wake_up_interruptible(&dev->wq)` trong `sb_read`. Kết quả: writer không được đánh thức nên FAIL ở kiểm tra "thread ghi tỉnh dậy trong vòng 5 s", mã thoát 1. Log: `logs/t05_mutant_no_wake_wq.log`. Hoàn nguyên driver: 8 PASS, mã thoát 0 |
| Ghi chú | Số byte giải phóng (100) lớn hơn 40 để đủ chỗ cho khối ghi nguyên khối (`write` ≤ 64 byte). Trường hợp giải phóng chưa đủ chỗ cho khối đó được kiểm bởi T06. |

## T06 — write ≤ 64 byte lưu nguyên khối

| Mục | Nội dung |
|---|---|
| Mã số | T06 (`tests/t06_write_atomic.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 6: `write()` tối đa 64 byte, mọi trường hợp, phải lưu toàn bộ một lần, không bao giờ xen kẽ với byte của tiến trình ghi khác |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi (blocking) cùng mở trên `/dev/sbpipe0`. Dung lượng `cap` lấy từ `get_cap()` |
| Các bước | 1. Làm đầy buffer, chỉ chừa 10 byte trống (`fill_to(wfd, cap - 10)`); chuẩn bị khối 64 byte nối tiếp mẫu `pat(cap - 10 + i)`.<br>2. Đặt `O_NONBLOCK`, `write(wfd, buf, 64)`, rồi trả fd về blocking.<br>3. Thread ghi blocking khối 64 byte; luồng chính chờ 300 ms, kiểm tra thread chưa trả về.<br>4. Đọc 53 byte (trống còn 63); chờ 300 ms, kiểm tra thread vẫn ngủ.<br>5. Đọc thêm 1 byte (trống đủ 64); chờ thread kết thúc tối đa 5 s.<br>6. Đọc phần còn lại của buffer, kiểm tra số byte và thứ tự |
| Kết quả mong đợi | 1. Buffer chứa `pat(0) .. pat(cap - 11)`, còn trống 10 byte.<br>2. Trả về -1 với `errno == EAGAIN`, không byte nào được lưu.<br>3. Thread vẫn đang ngủ.<br>4. 53 byte đọc ra là `pat(0) .. pat(52)`; thread vẫn ngủ vì trống 63 < 64.<br>5. Byte đọc thêm là `pat(53)`; thread tỉnh dậy trong 5 s và `write` trả về 64.<br>6. Phần còn lại dài đúng `cap` byte, nội dung liên tục `pat(54) .. pat(cap + 53)`, khối 64 byte nằm trọn sau dữ liệu cũ |
| Tiêu chí đạt | Cả 11 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: `write` ≤ 64 byte cũng bị ghi một phần (số byte cần chỗ trống luôn bằng 1). Kết quả: 5 FAIL (`EAGAIN` ở bước 2, thread vẫn ngủ ở bước 4, giá trị trả về `write`, số byte và thứ tự ở bước 6), mã thoát 1. Log: `logs/t06_mutant_partial_write.log`. Hoàn nguyên driver: 11 PASS, mã thoát 0 |
| Ghi chú | Kiểm tra "trống 63 byte vẫn ngủ" chứng minh writer kiểm tra lại điều kiện sau khi được đánh thức (vòng `while`). Tính nguyên khối khi nhiều writer chạy đồng thời được kiểm bởi stress test S1. |


## T07 — O_NONBLOCK: lẽ ra phải ngủ thì trả -EAGAIN

| Mục | Nội dung |
|---|---|
| Mã số | T07 (`tests/t07_nonblock.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 7: `read()` / `write()` mở với `O_NONBLOCK` mà lẽ ra phải ngủ thì trả về `-EAGAIN` |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi cùng mở trên `/dev/sbpipe0` với `O_NONBLOCK`; fd ghi giữ mở suốt test nên còn writer. Dung lượng `cap` lấy từ `get_cap()` |
| Các bước | (a) `read(rfd, buf, 16)` khi buffer rỗng.<br>(b) Làm đầy buffer (`fill_to(wfd, cap)`); `write(wfd, src, 1)`; `write(wfd, src, 200)`.<br>(c) Đọc ra 30 byte (trống còn 30); `write(wfd, src, 40)`; `write(wfd, src, 30)`; `write(wfd, src, 1)`. Đo thời gian của các lời gọi ở mỗi tình huống |
| Kết quả mong đợi | (a) Trả về -1 với `errno == EAGAIN` (rỗng nhưng còn writer, không trả 0).<br>(b) Cả hai `write` trả về -1 với `errno == EAGAIN` (khối ≤ 64 byte và khối > 64 byte khi buffer đầy).<br>(c) `write` 40 byte trả về -1/`EAGAIN` (khối ≤ 64 byte, thiếu chỗ nên không ghi nửa chừng); `write` đúng 30 byte trả về 30; `write` 1 byte tiếp theo trả về -1/`EAGAIN` (buffer đầy lại).<br>Mọi lời gọi trả về dưới 300 ms, không bị chặn |
| Tiêu chí đạt | Cả 11 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`, xảy ra khi driver bỏ qua `O_NONBLOCK` và ngủ) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: nhánh nonblocking của `sb_write` trả 0 thay vì `-EAGAIN`. Kết quả: 4 FAIL (write 1 byte và 200 byte khi đầy ở (b), write 40 byte và write 1 byte ở (c)), các kiểm tra `read` và kiểm tra thời gian vẫn PASS, mã thoát 1. Log: `logs/t07_mutant_nonblock_ret0.log`. Hoàn nguyên driver: 11 PASS, mã thoát 0 |
| Ghi chú | Ở (a) phải còn writer; nếu không `read` trả 0 (hết file), đó là hành vi của T03. Việc `write` đúng 30 byte thành công ở (c) chứng minh lần `write` 40 byte bị từ chối không lưu byte nào. |

## T08 — signal khi đang ngủ: read/write trả -ERESTARTSYS

| Mục | Nội dung |
|---|---|
| Mã số | T08 (`tests/t08_signal.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 8: `read()` / `write()` đang ngủ thì nhận tín hiệu (signal) trả về `-ERESTARTSYS` |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi (blocking) cùng mở trên `/dev/sbpipe0`; fd ghi giữ mở suốt test. Handler `SIGUSR1` đăng ký bằng `sigaction` (không dùng `signal()`); signal gửi bằng `pthread_kill` tới đúng thread đang ngủ. Dung lượng `cap` lấy từ `get_cap()` |
| Các bước | (a) Handler không có `SA_RESTART`. Thread gọi `read(rfd, buf, 16)` trên buffer rỗng; chờ 300 ms, kiểm tra đang ngủ; gửi `SIGUSR1`; chờ thread kết thúc tối đa 5 s.<br>(b) Handler có `SA_RESTART`. Thread gọi `read` trên buffer rỗng; chờ 300 ms; gửi `SIGUSR1`; chờ 300 ms, kiểm tra handler đã chạy và thread vẫn ngủ; ghi 1 byte bằng `wfd`; chờ thread kết thúc tối đa 5 s.<br>(c) Handler không có `SA_RESTART`. Làm đầy buffer (`fill_to(wfd, cap)`); thread gọi `write(wfd, buf, 40)`; chờ 300 ms, kiểm tra đang ngủ; gửi `SIGUSR1`; chờ thread kết thúc tối đa 5 s |
| Kết quả mong đợi | (a) Thread đọc thoát khỏi `read`, trả về -1 với `errno == EINTR`, handler đã chạy (kernel trả `-ERESTARTSYS`, không có `SA_RESTART` nên người dùng thấy `EINTR`).<br>(b) Handler đã chạy nhưng `read` tự chạy lại và thread vẫn ngủ; sau khi ghi 1 byte, thread tỉnh dậy và `read` trả về 1.<br>(c) Thread ghi thoát khỏi `write`, trả về -1 với `errno == EINTR`, handler đã chạy |
| Tiêu chí đạt | Cả 17 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: `sb_read` trả `-EINTR` thay vì `-ERESTARTSYS`. Kết quả: 2 FAIL ở (b) (`read` không tự chạy lại sau signal và trả -1 thay vì 1); (a) và (c) vẫn PASS vì cả hai cách đều cho người dùng thấy `EINTR`. Mã thoát 1. Log: `logs/t08_mutant_eintr.log`. Hoàn nguyên driver: 17 PASS, mã thoát 0 |
| Ghi chú | Tình huống (b) là bằng chứng phân biệt `-ERESTARTSYS` với `-EINTR`: chỉ `-ERESTARTSYS` mới được kernel chạy lại khi handler có `SA_RESTART`. Không dùng `signal()` vì glibc luôn bật `SA_RESTART`, khiến (a) và (c) không thấy `EINTR`. |

## T09 — con trỏ user không hợp lệ: -EFAULT, buffer không đổi

| Mục | Nội dung |
|---|---|
| Mã số | T09 (`tests/t09_efault.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 9: `read()` / `write()` với con trỏ user không hợp lệ trả về `-EFAULT`; buffer không thay đổi |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc mở `O_NONBLOCK`, fd ghi blocking, cùng trên `/dev/sbpipe0`. Chuẩn bị hai loại con trỏ sai: `(void *)1` (đặt trong biến `volatile` để gcc không cảnh báo), và `edge` cách ranh giới 4 byte trong vùng `mmap` hai trang đã `munmap` trang sau (4 byte đầu hợp lệ, phần còn lại không). Trước mỗi tình huống, ghi sẵn 8 byte "ABCDEFGH" |
| Các bước | (a) `read(rfd, (void *)1, 8)`; rồi đọc ra toàn bộ buffer.<br>(b) `read(rfd, edge, 8)`; rồi đọc ra toàn bộ buffer.<br>(c) `write(wfd, (void *)1, 8)`; rồi đọc ra toàn bộ buffer.<br>(d) `write(wfd, edge, 8)`; rồi đọc ra toàn bộ buffer |
| Kết quả mong đợi | Cả bốn lời gọi trả về -1 với `errno == EFAULT`. Sau mỗi lần, buffer chứa đúng 8 byte "ABCDEFGH" rồi rỗng: phía `read` không bị lấy mất byte nào, phía `write` không lưu thừa byte nào (kể cả khi copy đã làm dở 4 byte đầu rồi mới gặp lỗi) |
| Tiêu chí đạt | Cả 12 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng M4: cập nhật `head`/`count` (trong `sb_read`) và `count` (trong `sb_write`) trước khi gọi `copy_to_user`/`copy_from_user`. Kết quả: 4 FAIL, đều là kiểm tra "buffer vẫn nguyên" của (a), (b), (c), (d); các kiểm tra `EFAULT` vẫn PASS vì giá trị trả về đúng, chỉ trạng thái buffer sai. Mã thoát 1. Log: `logs/t09_mutant_commit_before_copy.log`. Hoàn nguyên driver: 12 PASS, mã thoát 0 |
| Ghi chú | Fd đọc mở `O_NONBLOCK` để driver lỗi cho FAIL thay vì treo ở `read` blocking. Hai loại con trỏ sai kiểm hai tình huống khác nhau: lỗi ngay từ đầu (`(void *)1`) và lỗi giữa chừng khi copy (`edge`). |

## T10 — poll báo đúng trạng thái đọc/ghi và đánh thức đúng lúc

| Mục | Nội dung |
|---|---|
| Mã số | T10 (`tests/t10_poll.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 10: `poll()` mọi trường hợp báo đọc được khi có dữ liệu, ghi được khi còn chỗ trống |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp. `/dev/sbpipe0` rỗng (`drain(0)`). Fd đọc và fd ghi (blocking) cùng mở trên `/dev/sbpipe0`. Dung lượng `cap` lấy từ `get_cap()`. Trạng thái tức thời hỏi bằng `poll()` timeout 0; trạng thái chờ dùng thread gọi `poll()` timeout 8 s |
| Các bước | P1. Buffer rỗng, còn writer: `poll` trên fd đọc (`POLLIN`) và fd ghi (`POLLOUT`).<br>P2. Ghi 3 byte: `poll` `POLLIN` và `POLLOUT`.<br>P3. Làm đầy buffer: `poll` `POLLOUT` và `POLLIN`.<br>P4. Đọc ra 1 byte (trống còn đúng 1 byte): `poll` `POLLOUT`.<br>P5. Thread `poll(POLLIN)` trên buffer rỗng; sau 300 ms ghi 1 byte.<br>P6. Làm đầy buffer; thread `poll(POLLOUT)`; sau 300 ms đọc ra 1 byte.<br>P7. Thread `poll(POLLIN)` trên buffer rỗng; sau 300 ms đóng fd ghi (writer cuối).<br>P8. Hết writer: `poll` khi rỗng; ghi 3 byte rồi đóng writer, `poll`; đọc hết 3 byte, `poll` |
| Kết quả mong đợi | P1. Không `POLLIN`, không `POLLHUP`; có `POLLOUT`.<br>P2. Có `POLLIN`; vẫn có `POLLOUT`.<br>P3. Không `POLLOUT`; có `POLLIN`.<br>P4. Có `POLLOUT` (còn ít nhất 1 byte trống).<br>P5. Thread đang chờ; sau khi ghi, tỉnh dậy trong 5 s, `poll` trả 1 và báo `POLLIN`.<br>P6. Thread đang chờ; sau khi đọc, tỉnh dậy trong 5 s, `poll` trả 1 và báo `POLLOUT`.<br>P7. Thread đang chờ; sau khi writer cuối đóng, tỉnh dậy trong 5 s, `poll` trả 1 và báo `POLLHUP`.<br>P8. Rỗng, hết writer: `POLLHUP`, không `POLLIN`. Còn dữ liệu, hết writer: `POLLIN`, chưa `POLLHUP`. Đọc hết: chỉ còn `POLLHUP` |
| Tiêu chí đạt | Cả 27 kiểm tra `CHECK` PASS, in `failures=0`, mã thoát 0 |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 s (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: `sb_poll` thiếu `poll_wait` trên hàng đợi `wq`. Kết quả: P1 đến P5 PASS, P6 FAIL ở "poll tỉnh dậy trong vòng 5 s" (writer chờ `POLLOUT` không được `sb_read` đánh thức), test dừng sớm, `failures=1`, mã thoát 1. Log: `logs/t10_mutant_poll_no_wq.log`. Hoàn nguyên driver: 27 PASS, mã thoát 0 |
| Ghi chú | `POLLHUP` chỉ báo khi `count == 0` và `writers == 0` (thiết kế điểm 5), nên khi còn dữ liệu mà hết writer chỉ báo `POLLIN`. Test này thay thế bản thử nghiệm ban đầu `test_poll.c`. |

### T11 - rmmod bị từ chối khi còn file đang mở

| Mục | Nội dung |
|---|---|
| Mã số | T11 (`tests/t11_rmmod_busy.c`) |
| Yêu cầu | Hành vi bắt buộc dòng 11: rmmod bị từ chối khi còn file đang mở |
| Điều kiện ban đầu | Module sbpipe đã nạp, không tiến trình nào đang mở `/dev/sbpipe0`, chạy với quyền root |
| Các bước | 1. Đọc `/sys/module/sbpipe/refcnt` làm giá trị gốc.<br>2. Mở `/dev/sbpipe0` và giữ fd.<br>3. Đọc lại `refcnt`, phải lớn hơn giá trị gốc (nếu không thì dừng, không gọi rmmod).<br>4. Chạy `rmmod sbpipe`.<br>5. Kiểm tra `/sys/module/sbpipe` còn tồn tại.<br>6. Ghi 1 byte rồi đọc lại qua fd đang mở.<br>7. Đóng fd, đọc `refcnt`. |
| Kết quả mong đợi | 3. `refcnt` tăng.<br>4. `rmmod` thoát với mã khác 0 ("Module sbpipe is in use").<br>5. Module vẫn còn.<br>6. Ghi trả về 1, đọc lại đúng byte.<br>7. `refcnt` trở về giá trị gốc. |
| Tiêu chí đạt | 7/7 CHECK PASS, `failures=0`, exit 0 |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1) |
| Mutant | Bỏ cả hai `.owner = THIS_MODULE` (fops và cdev) làm `refcnt` không tăng, test FAIL (`logs/t11_mutant_no_owner.log`). Chỉ bỏ một chỗ thì test vẫn PASS vì kernel giữ module qua cả hai đường. |

### T12 - rmmod sạch sau khi đóng hết file

| Mục | Nội dung |
|---|---|
| Mã số | T12 (`tests/t12_rmmod_clean.c`) |
| Yêu cầu | Hành vi bắt buộc dòng 11: rmmod sạch khi không còn file mở |
| Điều kiện ban đầu | Module sbpipe đã nạp, `./sbpipe.ko` có trong thư mục hiện tại, chạy với quyền root |
| Các bước | 1. Mở, ghi 1 byte, đọc lại, đóng lần lượt `/dev/sbpipe0` và `/dev/sbpipe1`.<br>2. Đọc `/sys/module/sbpipe/refcnt`.<br>3. Chạy `rmmod sbpipe`.<br>4. Kiểm `/proc/devices`, `/sys/class/sbpipe`, `/dev/sbpipe0`, `/dev/sbpipe1`, `/sys/module/sbpipe`.<br>5. Lặp 20 lần: `insmod ./sbpipe.ko`, kiểm đủ dấu vết, ghi và đọc lại trên cả hai thiết bị, `rmmod sbpipe`, kiểm không còn dấu vết.<br>6. Nạp lại module để các test sau chạy tiếp. |
| Kết quả mong đợi | 1. Ghi và đọc lại đúng trên cả hai thiết bị.<br>2. `refcnt` bằng 0.<br>3. `rmmod` thoát với mã 0.<br>4. Cả năm chỗ đều không còn dấu vết.<br>5. 20/20 vòng: insmod và rmmod thành công, đủ dấu vết sau insmod, không còn dấu vết sau rmmod.<br>6. Module đã được nạp lại. |
| Tiêu chí đạt | 16/16 CHECK PASS, `failures=0`, exit 0 |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1) |
| Mutant | Comment `unregister_chrdev_region()` trong `sb_exit()` làm `/proc/devices` còn dòng `sbpipe` sau rmmod, 2 CHECK FAIL (`logs/t12_mutant_no_unregister.log`). Mutant làm rò số major trong kernel nên phải khởi động lại guest sau khi chạy. |

### T13 - Hai thiết bị độc lập, node /dev tự tạo và tự mất

| Mục | Nội dung |
|---|---|
| Mã số | T13 (`tests/t13_two_devices.c`) |
| Yêu cầu | Đặc tả: hai thiết bị `/dev/sbpipe0` và `/dev/sbpipe1`, mỗi thiết bị có buffer, khóa và hàng đợi riêng; node do kernel tạo (không mknod tay) |
| Điều kiện ban đầu | Module sbpipe đã nạp, `./sbpipe.ko` có trong thư mục hiện tại, không còn file mở, chạy với quyền root |
| Các bước | A. Đọc số major trong `/proc/devices`; `stat` hai node.<br>B1. Ghi "AAAA" vào sbpipe0; đọc không khối từ sbpipe1.<br>B2. Ghi "BB" vào sbpipe1; đọc lại từng thiết bị.<br>B3. Lấp đầy sbpipe0; ghi 64 byte mẫu vào sbpipe1; ghi 1 byte vào sbpipe0; đọc lại sbpipe1.<br>B4. Một thread đọc blocking trên sbpipe0 (rỗng); ghi "x" vào sbpipe1; ghi "yz" vào sbpipe0.<br>C. `rmmod sbpipe`, kiểm hai node; `insmod ./sbpipe.ko`, kiểm hai node và major, minor. |
| Kết quả mong đợi | A. Hai node là file ký tự, major khớp `/proc/devices`, minor 0 và 1.<br>B1. sbpipe1 vẫn rỗng (EAGAIN).<br>B2. sbpipe0 đọc ra đúng "AAAA", sbpipe1 đọc ra đúng "BB".<br>B3. sbpipe0 đầy (ghi trả EAGAIN) nhưng sbpipe1 ghi và đọc lại đúng 64 byte.<br>B4. Ghi vào sbpipe1 không đánh thức reader của sbpipe0; ghi vào sbpipe0 thì reader tỉnh và nhận đúng "yz".<br>C. Sau rmmod hai node biến mất; sau insmod hai node xuất hiện lại, đúng loại, major và minor. |
| Tiêu chí đạt | 20/20 CHECK PASS, `failures=0`, exit 0 |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1) |
| Mutant | `sb_open` luôn dùng `sb_devs[0]` thay cho `container_of()`: hai thiết bị dùng chung buffer và hàng đợi, 6 CHECK ở nhóm B FAIL, nhóm A và C vẫn PASS (`logs/t13_mutant_shared_dev.log`). |

### T14 - lseek, pread, pwrite bị từ chối với ESPIPE

| Mục | Nội dung |
|---|---|
| Mã số | T14 (`tests/t14_lseek_espipe.c`) |
| Yêu cầu | Đặc tả: sbpipe là thiết bị luồng, `lseek` trả `-1`/`ESPIPE` trên cả hai thiết bị |
| Điều kiện ban đầu | Module sbpipe đã nạp, không còn file mở, chạy với quyền root |
| Các bước | 1. Mở `/dev/sbpipe0` và `/dev/sbpipe1` (O_RDWR, O_NONBLOCK), ghi "abc" vào mỗi thiết bị.<br>2. Trên mỗi thiết bị gọi `lseek(fd, 0, SEEK_SET)`, `lseek(fd, 0, SEEK_CUR)`, `lseek(fd, 0, SEEK_END)`, `lseek(fd, 100, SEEK_SET)`.<br>3. Gọi `pread(fd, &c, 1, 0)` và `pwrite(fd, "x", 1, 0)` trên mỗi thiết bị.<br>4. Đọc lại từng thiết bị. |
| Kết quả mong đợi | 2. Cả 4 lệnh `lseek` trả `-1`, `errno == ESPIPE`.<br>3. `pread` và `pwrite` trả `-1`, `errno == ESPIPE`.<br>4. Mỗi thiết bị đọc ra đúng "abc" (các lệnh bị từ chối không đụng vào dữ liệu). |
| Tiêu chí đạt | 14/14 CHECK PASS, `failures=0`, exit 0 |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1) |
| Mutant | Mutant 1: comment `stream_open()` trong `sb_open`: `pread`/`pwrite` thành công, 6 CHECK FAIL, `lseek` vẫn bị từ chối vì `sb_fops` không có `.llseek` (`logs/t14_mutant_no_stream_open.log`). Mutant 2: bỏ `stream_open()` và thêm `.llseek = default_llseek`: `lseek` thành công, cả 14 CHECK FAIL (`logs/t14_mutant_llseek.log`). Cần cả hai thay đổi vì còn `stream_open` thì kernel vẫn chặn `lseek`. |

### T15 - Tham số capacity và vòng ring

| Mục | Nội dung |
|---|---|
| Mã số | T15 (`tests/t15_capacity.c`) |
| Yêu cầu | Đặc tả: tham số `capacity` (mặc định 4096); `capacity < 64` thì `insmod` thất bại; ring buffer hoạt động đúng qua điểm wrap |
| Điều kiện ban đầu | Module sbpipe đã nạp với tham số mặc định, `./sbpipe.ko` có trong thư mục hiện tại, không còn file mở, chạy với quyền root |
| Các bước | 1. Với module đang nạp mặc định: đọc `/sys/module/sbpipe/parameters/capacity`; đo dung lượng từng thiết bị bằng cách ghi từng byte tới khi `EAGAIN`; chạy kiểm wrap.<br>2. Gỡ và nạp lại với `capacity=128`; lặp bước 1 (sbpipe0, sbpipe1 cho phần đo; sbpipe0 cho phần wrap).<br>3. Gỡ và nạp lại với `capacity=64` (biên); đọc tham số, đo dung dượng sbpipe0 và chạy kiểm wrap.<br>4. Gỡ module; chạy `insmod ./sbpipe.ko capacity=63` rồi `capacity=0`; kiểm mã thoát, `/sys/module`, `/proc/devices`, `/sys/class`, `/dev`.<br>5. Nạp lại module với tham số mặc định. <br>Kiểm wrap: xen kẽ ghi khối 61 byte và đọc khối 47 byte (hai cỡ không chia hết dung lượng) tới khi đã ghi 5 lần dung lượng, rồi đọc nốt; mọi byte phải đúng mẫu và đúng thứ tự, tổng đọc bằng tổng ghi. |
| Kết quả mong đợi | 1-3. Tham số đọc ra đúng giá trị; mỗi thiết bị chứa đúng `capacity` byte; kiểm wrap đạt.<br>4. Cả hai `insmod` bị từ chối (mã thoát khác 0), module không nằm lại, không còn major, class, node.<br>5. Module nạp lại với `capacity` 4096. |
| Tiêu chí đạt | 20/20 CHECK PASS, `failures=0`, exit 0 |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1) |
| Mutant | Mutant 1: bỏ kiểm tra `capacity < MIN_CAPACITY` trong `sb_init`: `capacity=63` nạp được, 4 CHECK nhóm kiểm tham số FAIL (`logs/t15_mutant_no_capacity_check.log`). Mutant 2: `sb_read` quên offset `+ first` ở đoạn copy thứ hai: 4 CHECK wrap FAIL (`logs/t15_mutant_wrap_offset.log`). |

### S1 - Stress 4 writer + 4 reader

| Mục | Nội dung |
|---|---|
| Mã số | S1 (`tests/s1_stress.c`) |
| Yêu cầu | Đề bài: kiểm thử tải với tối thiểu 4 writer và 4 reader chạy đồng thời tối thiểu 60 giây; dữ liệu không bị mất, trùng, trộn; không treo |
| Điều kiện ban đầu | Module sbpipe đã nạp (capacity mặc định 4096), thiết bị `/dev/sbpipe0` rỗng, không còn file mở, chạy với quyền root. Biến môi trường `STRESS_SECONDS` (mặc định 60) chỉnh thời gian chạy khi phát triển. |
| Các bước | 1. Mở trước cả 4 fd ghi, rồi 4 fd đọc trên `/dev/sbpipe0`.<br>2. Chạy 4 reader rồi 4 writer, mỗi bên một thread, trong `STRESS_SECONDS` giây.<br>3. Mỗi writer lặp ghi bản ghi 64 byte (magic, id writer, seq, 44 byte mẫu, checksum FNV-1a), blocking, mỗi `write` phải trả đúng 64.<br>4. Mỗi reader lặp đọc 64 byte, kiểm định dạng và checksum, đánh dấu (writer, seq) vào bitmap dùng chung, kiểm seq của từng writer tăng dần theo từng reader.<br>5. Hết giờ: đặt cờ dừng; writer đóng fd; reader đọc nốt rồi nhận EOF. Chờ mọi thread trong hạn chung 20 giây.<br>6. Đối chiếu tổng kết: mất, trùng, sai checksum, sai thứ tự, tổng ghi so với tổng đọc; kiểm thiết bị rỗng và hết writer. |
| Kết quả mong đợi | 5. Mọi thread kết thúc đúng hạn (không treo).<br>3-4. Mọi `write` trả 64, mọi `read` trả 64 (không bản ghi bị cắt), không bản ghi sai định dạng hoặc sai checksum, không bản ghi bị đọc hai lần, không bản ghi bị mất, seq tăng dần theo từng reader.<br>6. Tổng bản ghi đọc bằng tổng bản ghi ghi; cả 4 writer ghi được dữ liệu; sau khi kết thúc thiết bị rỗng và `read` trả 0. |
| Tiêu chí đạt | 11/11 CHECK PASS, `failures=0`, exit 0; `dmesg` không có Oops, BUG, WARNING, lockdep, KASAN |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1), thread treo quá hạn, hoặc `dmesg` có cảnh báo từ kernel |
| Mutant | M1 bỏ khóa (`mutex_lock`, `mutex_unlock`, `mutex_lock_interruptible` thành no-op): 5 CHECK FAIL (sai checksum, đọc trùng, mất, tổng lệch, sai thứ tự), hơn 2 triệu bản ghi bị đọc trùng và mất sau 20 s (`logs/s1_mutant_m1_no_lock.log`). M2 `sb_read` ngủ khi giữ khóa: deadlock, 4 CHECK FAIL (writer và reader không kết thúc, không có dữ liệu), thoát sau 30 s nhờ hạn chờ chung (`logs/s1_mutant_m2_sleep_with_lock.log`). |

### S2 - Stress với kích thước thay đổi 1-300 byte

| Mục | Nội dung |
|---|---|
| Mã số | S2 (`tests/s2_stress_sizes.c`) |
| Yêu cầu | Đề bài: kiểm thử tải với kích thước ghi và đọc thay đổi (1-300 byte, gồm cả khối <= 64 byte nguyên khối và khối > 64 byte có thể bị ghi một phần); tổng số byte ghi bằng tổng số byte đọc |
| Điều kiện ban đầu | Module sbpipe đã nạp (capacity mặc định 4096), thiết bị `/dev/sbpipe1` rỗng, không còn file mở, chạy với quyền root. Biến môi trường `S2_SECONDS` (mặc định 30) chỉnh thời gian chạy. |
| Các bước | 1. Mở trước cả 4 fd ghi, rồi 4 fd đọc trên `/dev/sbpipe1`.<br>2. Chạy 4 reader rồi 4 writer, mỗi bên một thread, trong `S2_SECONDS` giây.<br>3. Mỗi writer lặp: chọn kích thước ngẫu nhiên 1..300, sinh nội dung ngẫu nhiên, ghi cho đủ (nếu `write` trả ít hơn thì ghi tiếp phần còn lại), cộng tổng byte và histogram 256 giá trị byte.<br>4. Mỗi reader lặp đọc với kích thước ngẫu nhiên 1..300 cho tới khi nhận EOF, cộng tổng byte và histogram.<br>5. Hết giờ: đặt cờ dừng; writer đóng fd; reader đọc nốt rồi nhận EOF. Chờ mọi thread trong hạn chung 20 giây.<br>6. Đối chiếu tổng byte và histogram giữa phía ghi và phía đọc; kiểm thiết bị rỗng và hết writer. |
| Kết quả mong đợi | 5. Mọi thread kết thúc đúng hạn (không treo).<br>3-4. Mọi `write` trả số byte hợp lệ (từ 1 tới số còn lại), mọi `read` trả không âm và không quá yêu cầu.<br>6. Tổng số byte đọc bằng tổng số byte ghi; histogram 256 giá trị byte khớp nhau; kích thước ghi phủ từ 1 đến 300 byte; cả 4 writer ghi được dữ liệu; sau khi kết thúc thiết bị rỗng và `read` trả 0. |
| Tiêu chí đạt | 9/9 CHECK PASS, `failures=0`, exit 0; `dmesg` không có Oops, BUG, WARNING, lockdep, KASAN |
| Tiêu chí không đạt | Bất kỳ CHECK FAIL (exit 1), thread treo quá hạn, hoặc `dmesg` có cảnh báo từ kernel |
| Mutant | Mutant 1: `sb_write` trả `count` thay vì số byte đã lưu: tổng byte ghi lớn hơn tổng byte đọc, 2 CHECK FAIL (tổng và histogram) (`logs/s2_mutant_write_ret_count.log`). Mutant 2: `sb_write` quên offset `+ first` ở đoạn copy thứ hai: tổng byte bằng nhau nhưng nội dung sai, 1 CHECK FAIL (histogram) (`logs/s2_mutant_write_wrap_offset.log`). |
