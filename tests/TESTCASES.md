# Mô tả test case — sbpipe

Quy ước chung: mỗi test là một chương trình C trong `tests/`, chạy trong guest
với quyền root sau khi nạp `sbpipe.ko`. Mã thoát 0 là đạt, 1 là có kiểm tra
FAIL, 2 là lỗi môi trường (ví dụ không mở được thiết bị). Mỗi test có
`alarm()` giới hạn thời gian; quá hạn thì tính là không đạt. Mọi test đều
bắt đầu bằng `drain(0)` để thiết bị `/dev/sbpipe0` rỗng.

## T01 — read khi có dữ liệu

| Mục | Nội dung |
|---|---|
| Mã số | T01 (`tests/t01_read_data.c`) |
| Yêu cầu kiểm tra | Bảng "Hành vi bắt buộc", dòng 1: `read()`, tình huống "có dữ liệu" phải trả về tối đa số byte yêu cầu, byte cũ nhất trước, và xóa chúng khỏi buffer |
| Điều kiện ban đầu | Module `sbpipe.ko` đã nạp với capacity mặc định. `/dev/sbpipe0` rỗng (`drain(0)`). Một fd đọc (`O_RDONLY`) và một fd ghi (`O_WRONLY`) cùng mở trên `/dev/sbpipe0`; fd ghi được giữ mở suốt test nên thiết bị luôn còn một tiến trình ghi |
| Các bước | 1. `write(wfd, "ABCDEFGH", 8)`. 2. `read(rfd, buf, 3)`. 3. `read(rfd, buf, 100)` (đọc blocking). 4. Đặt `O_NONBLOCK` cho fd đọc, rồi `read(rfd, buf, sizeof buf)` |
| Kết quả mong đợi | 1. Trả về 8. 2. Trả về 3, nội dung "ABC". 3. Trả về 5 (số byte đang có, không chờ đủ 100), nội dung "DEFGH". 4. Trả về -1 với `errno == EAGAIN` (buffer rỗng, còn tiến trình ghi) |
| Tiêu chí đạt | Cả 6 kiểm tra `CHECK` đều PASS, in `failures=0`, mã thoát 0, trong vòng 10 giây |
| Tiêu chí không đạt | Bất kỳ `CHECK` nào FAIL (mã thoát 1), hoặc quá 10 giây (`alarm`) |
| Kiểm chứng test | Đã chạy trên driver cố ý hỏng: bỏ dòng `count -= n` trong `sb_read`. Kết quả: 3 FAIL (số byte và nội dung của bước 3, và `EAGAIN` của bước 4), mã thoát 1. Log: `logs/t01_mutant_count_dec.log`. Sau khi hoàn nguyên driver: 6 PASS, mã thoát 0 |
| Ghi chú | Bước 4 chứng minh dữ liệu đã đọc bị xóa khỏi buffer. Hành vi `O_NONBLOCK` ở các tình huống khác được kiểm bởi T07. |
