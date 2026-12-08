# Ứng dụng Client–Server TCP Quản Lý Danh Mục Địa Điểm (C11 / POSIX Socket)

Ứng dụng mạng client–server viết bằng ngôn ngữ **C chuẩn C11** trên Linux, sử dụng **POSIX Socket** và mô hình **I/O Multiplexing (`poll()`)** đơn tiến trình, đơn luồng, không dùng thư viện bên thứ ba.

---

## 1. Cách biên dịch và chạy

### Yêu cầu môi trường
- Linux (hoặc WSL Ubuntu), trình biên dịch `gcc`, `make`.
- Cờ biên dịch chuẩn: `gcc -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L`.

### Biên dịch
```bash
make          # Tạo file thực thi ./server và ./client
make asan     # (Tùy chọn) Biên dịch kèm AddressSanitizer/UBSan để kiểm tra rò rỉ bộ nhớ
make clean    # Xóa build/, server, client
```

### Khởi chạy
- Terminal 1 (Server):
```bash
./server 8080
```
- Terminal 2, 3, 4 (Các Client):
```bash
./client 127.0.0.1 8080
```

> Lưu ý: Tắt server an toàn bằng `Ctrl+C` (`SIGINT`) hoặc `SIGTERM` để server tự động lưu toàn bộ dữ liệu xuống `data/` và giải phóng bộ nhớ.

---

## 2. Kiến trúc hệ thống & Kiến thức 7 chương

### Sơ đồ module
```text
+-------------------+       +-------------------+
|   src/server.c    |       |   src/client.c    |
| (poll loop, app)  |       | (poll stdin+sock) |
+---------+---------+       +---------+---------+
          |                           |
          +-------------+-------------+
                        |
          +-------------+-------------+
          |                           |
+---------v---------+       +---------v---------+
|     net (.h/.c)   |       |  protocol (.h/.c) |
| poll(), O_NONBLOCK|       | parse, validate   |
| recv/send buffer  |       | OK / ERR / EVT    |
+-------------------+       +-------------------+
          |
          +--------+--------+--------+--------+--------+
          |        |        |        |        |        |
      +---v--+ +---v---+ +--v----+ +-v-----+ +v------+ +v-------+
      |logger| |account| |session| | place | |friend | | share  |
      +------+ +-------+ +-------+ +-------+ +-------+ +--------+
                   |                   |         |         |
                   +-------------------+----+----+---------+
                                            |
                                    +-------v-------+
                                    |storage (.h/.c)|
                                    | data/*.txt    |
                                    +---------------+
```

### Áp dụng kiến thức 7 chương Lập trình mạng
- **Chương 1 (Tổng quan TCP/IP)**: Giao thức ứng dụng hướng dòng chạy trên TCP tin cậy, phân biệt ranh giới thông điệp bằng ký tự `'\n'`.
- **Chương 2 (Lập trình C cho ứng dụng mạng)**: Cấp phát động bằng `calloc`/`realloc` (`NetServer.pfds`, `NetServer.clients`, `send_buf`, các kho dữ liệu `AccountStore`, `PlaceStore`, `FriendStore`, `ShareStore`), thao tác file an toàn (`fopen`, `fprintf`, `rename`), kiểm tra mọi giá trị trả về, dùng `snprintf` tránh tràn bộ đệm.
- **Chương 3 (Socket cơ bản)**: `socket()`, `setsockopt(SO_REUSEADDR)`, `bind()`, `listen()`, `accept()`, `connect()`, `getaddrinfo()`, chuyển đổi byte order (`htons`, `htonl`, `ntohs`), `inet_ntop()`.
- **Chương 4 (TCP Socket)**: `send()` / `recv()` kèm xử lý `EINTR`, `recv() == 0` (đóng kết nối), bỏ qua `SIGPIPE`, hàm `net_send_all()` xử lý gửi một phần (partial send).
- **Chương 5 & 6 (So sánh mô hình đồng thời)**: Không dùng `fork()` hay `pthread` cho phục vụ client mà chọn mô hình I/O multiplexing đơn luồng ở Chương 7 để tránh chi phí tạo tiến trình/luồng và tránh tranh chấp dữ liệu dùng chung.
- **Chương 7 (I/O Multiplexing & Non-blocking)**:
  - Server dùng `poll()` theo dõi đồng thời `listen_fd` (`pfds[0]`) và tối thiểu 64+ socket client (`pfds[1..nfds-1]`, khởi tạo 128 và tự động mở rộng gấp đôi bằng `realloc`).
  - Tất cả socket đặt `O_NONBLOCK` qua `fcntl()`. Khi `send()` gặp `EAGAIN`/`EWOULDBLOCK`, phần dư được đưa vào `ClientConn.send_buf` và bật `POLLOUT`; khi xả xong thì tắt `POLLOUT`.
  - Timeout `poll(..., 1000)` (1 giây) cho phép kiểm tra định kỳ `session_check_idle_timeouts()` để đóng phiên quá 300 giây không hoạt động và phản hồi `SIGINT`/`SIGTERM`.
  - Client dùng `poll()` theo dõi đồng thời `STDIN_FILENO` và socket để hiển thị ngay các sự kiện `EVT ...` do server chủ động đẩy dù người dùng chưa gõ lệnh.

### Cấu trúc dữ liệu chính
- [`ClientConn`](include/net.h): `fd`, `poll_idx`, `ip`, `port`, `recv_buf[4096]`, `recv_len`, `send_buf` (động), `send_len`, `send_cap`, `logged_in`, `username`, `last_active`, `close_after_send`, `fatal_error`.
- [`NetServer`](include/net.h): `listen_fd`, `pfds`, `clients`, `nfds`, `capacity`.
- [`ParsedCommand`](include/protocol.h): `type`, `raw_cmd`, `username`, `password`, `new_password`, `id`, `name`, `category`, `address`, `note`, `targets[][]`, `target_count`.
- [`AccountStore`](include/account.h), [`PlaceStore`](include/place.h), [`FriendStore`](include/friend.h), [`ShareStore`](include/share.h): mảng động tự tăng kích thước.

---

## 3. Đặc tả giao thức ứng dụng

- Truyền dạng văn bản UTF-8, kết thúc mỗi thông điệp bằng `'\n'`, độ dài tối đa **1024 byte** (vượt quá trả `ERR 400` và đóng kết nối).
- Tên lệnh **không phân biệt hoa thường**.
- Dữ liệu trường không được chứa `'|'` hoặc `'\n'`.
- Phản hồi thành công: `OK <thông tin>` hoặc `OK <n>` theo sau bởi `n` dòng dữ liệu.
- Phản hồi lỗi: `ERR <mã> <mô tả>` (`400` sai cú pháp/dữ liệu, `401` chưa đăng nhập/sai thông tin, `403` không có quyền, `404` không tìm thấy, `409` xung đột/trùng, `500` lỗi server).
- Sự kiện đẩy: `EVT <loại> <tham số>` (ví dụ `EVT SHARE_PENDING 2`).

| Nhóm | Lệnh | Tham số & Quy tắc | Phản hồi thành công |
|---|---|---|---|
| Tài khoản | `REGISTER <user> <pass>` | `user` 3–20 ký tự `[A-Za-z0-9_]`; `pass` 6–64 ký tự không khoảng trắng | `OK Registered <user>` |
| Tài khoản | `LOGIN <user> <pass>` | Tối đa 1 phiên online/tài khoản | `OK Logged in as <user>` (+ `EVT SHARE_PENDING <n>` nếu có) |
| Tài khoản | `LOGOUT` | Yêu cầu đã đăng nhập | `OK Logged out` |
| Tài khoản | `CHANGE_PASS <old> <new>` | Yêu cầu đã đăng nhập; `old` khớp | `OK Password updated` |
| Tài khoản | `WHOAMI` | Yêu cầu đã đăng nhập | `OK <user>` |
| Địa điểm | `CATEGORIES` | Liệt kê 5 danh mục gợi ý | `OK 5` + 5 dòng danh mục |
| Địa điểm | `ADD_PLACE <tên>\|<danh mục>\|<địa chỉ>\|<ghi chú>` | Tên, danh mục, địa chỉ khác rỗng; cho phép danh mục tự nhập | `OK <id>` |
| Địa điểm | `LIST_PLACES [danh mục]` | Lọc theo danh mục nếu có | `OK <n>` + `n` dòng `<id>\|<tên>\|<danh mục>\|<địa chỉ>\|<ghi chú>\|<OWN\|SHARED:user>` |
| Địa điểm | `EDIT_PLACE <id>\|<tên>\|<danh mục>\|<địa chỉ>\|<ghi chú>` | Chỉ sửa địa điểm của chính mình | `OK Updated place <id>` |
| Địa điểm | `DELETE_PLACE <id>` | Chỉ xóa địa điểm của chính mình | `OK Deleted place <id>` |
| Bạn bè | `FRIEND_ADD <user>` | `user` tồn tại, không tự kết bạn, không trùng lời mời | `OK Friend request sent to <user>` |
| Bạn bè | `FRIEND_REQUESTS` | Liệt kê lời mời đang chờ tới mình | `OK <n>` + `n` dòng `<requester>` |
| Bạn bè | `FRIEND_ACCEPT <user>` | Chấp nhận lời mời từ `<user>` | `OK Accepted friend request from <user>` |
| Bạn bè | `FRIEND_REJECT <user>` | Từ chối lời mời từ `<user>` | `OK Rejected friend request from <user>` |
| Bạn bè | `FRIEND_REMOVE <user>` | Hủy kết bạn | `OK Removed friend <user>` |
| Bạn bè | `FRIEND_LIST` | Liệt kê bạn bè kèm trạng thái | `OK <n>` + `n` dòng `<user>\|<ONLINE\|OFFLINE>` |
| Chia sẻ | `SHARE <place_id> <u1>[,<u2>...]` | Chỉ chia sẻ địa điểm mình sở hữu cho người đã là bạn | `OK Shared place <id> with <k> friend(s)` (+ đẩy `EVT SHARE_PENDING` cho bạn online) |
| Chia sẻ | `SHARED_INBOX` | Liệt kê đề xuất đang chờ `PENDING` | `OK <n>` + `n` dòng `<share_id>\|<from>\|<tên>\|<danh mục>\|<địa chỉ>\|<ghi chú>` |
| Chia sẻ | `SHARE_SAVE <share_id>` | Sao chép vào danh mục cá nhân với nguồn `SHARED:<from>` | `OK Saved as place <new_id>` |
| Chia sẻ | `SHARE_DISMISS <share_id>` | Bỏ qua đề xuất chia sẻ | `OK Dismissed share <share_id>` |

---

## 4. Định dạng file dữ liệu (`data/`)

Tất cả được nạp vào bộ nhớ khi khởi động và ghi nguyên tử ngay sau mỗi thay đổi (ghi ra `*.tmp` rồi gọi `rename()`):

- `data/users.txt`: `username|password` (mật khẩu lưu văn bản thường theo yêu cầu đề bài)
- `data/places.txt`: `id|owner|name|category|address|note|source` (`source` là `OWN` hoặc `SHARED:<username>`)
- `data/friends.txt`: `requester|addressee|status` (`PENDING` hoặc `ACCEPTED`)
- `data/shares.txt`: `id|place_id|from_user|to_user|status|name|category|address|note` (`PENDING`, `SAVED`, `DISMISSED`)
- `data/server.log`: `[YYYY-MM-DD HH:MM:SS] [LEVEL] IP:port user=<u|-> cmd=<action> result=<result>`

---

## 5. Bảng ánh xạ Tiêu chí chấm điểm (20 điểm) → File / Hàm cài đặt

| Tiêu chí | Điểm | File & Hàm cài đặt |
|---|---|---|
| Xử lý truyền dòng (`\n`, partial recv/send, buffer từng client) | 1 | `include/net.h`, `src/net.c`: `ClientConn.recv_buf`, `net_read_client()`, `net_send_all()` |
| Cơ chế vào/ra socket trên server (`poll()`, non-blocking, >=64 client, `send_buf` + `POLLOUT`) | 2 | `src/net.c`: `net_server_init()`, `net_ensure_capacity()`, `net_accept_clients()`, `net_queue_send()`, `net_flush_send()`; `src/server.c`: `main()` |
| Đăng ký và quản lý tài khoản (`REGISTER`, `CHANGE_PASS`, kiểm tra hợp lệ/trùng, `users.txt`) | 2 | `src/protocol.c`: `proto_is_valid_username()`, `proto_is_valid_password()`; `src/account.c`: `account_register()`, `account_change_password()`; `src/storage.c`: `storage_save_users()` |
| Đăng nhập và quản lý phiên (`LOGIN`/`LOGOUT`, 1 phiên/tài khoản, idle 300s, dọn khi ngắt) | 2 | `src/session.c`: `session_find_by_username()`, `session_attach()`, `session_detach()`, `session_check_idle_timeouts()`; `src/server.c`: `handle_login()`, `handle_logout()`, `on_disconnect()` |
| Lấy danh sách địa điểm yêu thích (`LIST_PLACES` + lọc danh mục) | 1 | `src/server.c`: `handle_list_places()`; `src/client.c`: `print_list_item()` |
| Lưu địa điểm yêu thích (`ADD_PLACE` + danh mục gợi ý + lưu bền) | 2 | `src/place.c`: `PLACE_SUGGESTED_CATEGORIES`, `place_add()`; `src/server.c`: `handle_categories()`, `handle_add_place()`; `src/storage.c`: `storage_save_places()` |
| Sửa thông tin địa điểm (`EDIT_PLACE`) | 1 | `src/place.c`: `place_edit()`; `src/server.c`: `handle_edit_place()` |
| Xóa thông tin địa điểm (`DELETE_PLACE`) | 1 | `src/place.c`: `place_delete()`; `src/server.c`: `handle_delete_place()` |
| Gửi lời mời kết bạn (`FRIEND_ADD`) | 1 | `src/friend.c`: `friend_send_request()`; `src/server.c`: `handle_friend_add()` |
| Chấp nhận/Từ chối lời mời (`FRIEND_ACCEPT`/`FRIEND_REJECT`) | 1 | `src/friend.c`: `friend_accept()`, `friend_reject()`; `src/server.c`: `handle_friend_accept()`, `handle_friend_reject()` |
| Hủy kết bạn (`FRIEND_REMOVE`) | 1 | `src/friend.c`: `friend_remove()`; `src/server.c`: `handle_friend_remove()` |
| Hiển thị danh sách bạn bè (`FRIEND_LIST` + online/offline) | 1 | `src/server.c`: `handle_friend_list()`; `src/session.c`: `session_is_online()` |
| Tag bạn bè vào địa điểm chia sẻ (`SHARE` nhiều bạn, kiểm tra bạn bè) | 2 | `src/share.c`: `share_create_batch()`; `src/friend.c`: `friend_are_friends()`; `src/server.c`: `handle_share()` |
| Nhận địa điểm được bạn tag (`EVT` khi login/online, `SHARED_INBOX`, `SHARE_SAVE`, nguồn `SHARED`) | 1 | `src/share.c`: `share_count_pending()`, `share_save()`; `src/server.c`: `handle_login()`, `handle_shared_inbox()`, `handle_share_save()`; `src/client.c`: `handle_server_line()`, `print_list_item()` |
| Ghi log hoạt động (`data/server.log`) | 1 | `src/logger.c`: `logger_init()`, `logger_log_client()`, `logger_log_sys()` |

---

## 6. Kịch bản demo từng bước (3 client: `alice`, `bob`, `carol`)

Mở 4 terminal:
- **Terminal 0 (Server)**: `./server 8080`
- **Terminal 1 (alice)**: `./client 127.0.0.1 8080`
- **Terminal 2 (bob)**: `./client 127.0.0.1 8080`
- **Terminal 3 (carol)**: `./client 127.0.0.1 8080`

### Bước 1: Đăng ký và đăng nhập
Trên Terminal 1 (`alice`):
```text
REGISTER alice 123456
-> OK Registered alice
REGISTER bob 123456
-> OK Registered bob
REGISTER carol 123456
-> OK Registered carol
LOGIN alice 123456
-> OK Logged in as alice
```
Trên Terminal 2 (`bob`) và Terminal 3 (`carol`):
```text
LOGIN bob 123456
-> OK Logged in as bob
LOGIN carol 123456
-> OK Logged in as carol
```

### Bước 2: Quản lý địa điểm (danh mục gợi ý, danh mục tự nhập, sửa, xóa)
Trên Terminal 1 (`alice`):
```text
CATEGORIES
-> OK 5 (Tổng: 5)
->   - Cửa hàng ăn uống
->   - Cửa hàng cà phê
->   - Rạp phim
->   - Cửa hàng thời trang
->   - Khác

ADD_PLACE Highlands Coffee|Cửa hàng cà phê|123 Lê Lợi|View đẹp
-> OK 1
ADD_PLACE Trà Chanh Nhà Thờ|Quán vỉa hè|40 Nhà Chung|
-> OK 2
LIST_PLACES
-> OK 2 (Tổng: 2)
->   #1 | Highlands Coffee | Cửa hàng cà phê | 123 Lê Lợi | Ghi chú: View đẹp | [Của tôi]
->   #2 | Trà Chanh Nhà Thờ | Quán vỉa hè | 40 Nhà Chung | Ghi chú: - | [Của tôi]

EDIT_PLACE 2|Trà Chanh Phố Cổ|Quán vỉa hè|42 Nhà Chung|Mở tối
-> OK Updated place 2
DELETE_PLACE 2
-> OK Deleted place 2
```

### Bước 3: Kết bạn
Trên Terminal 1 (`alice`):
```text
FRIEND_ADD bob
-> OK Friend request sent to bob
FRIEND_ADD carol
-> OK Friend request sent to carol
```
Trên Terminal 2 (`bob`) và Terminal 3 (`carol`):
```text
FRIEND_REQUESTS
-> OK 1 (Tổng: 1)
->   - Lời mời kết bạn từ: alice
FRIEND_ACCEPT alice
-> OK Accepted friend request from alice
```
Cho `bob` đăng xuất để kiểm tra trường hợp chia sẻ khi bạn đang **offline** (Terminal 2):
```text
LOGOUT
-> OK Logged out
```
Trên Terminal 1 (`alice`), kiểm tra danh sách bạn bè:
```text
FRIEND_LIST
-> OK 2 (Tổng: 2)
->   - bob [OFFLINE]
->   - carol [ONLINE]
```

### Bước 4: Chia sẻ địa điểm khi `bob` offline và `carol` online
Trên Terminal 1 (`alice`):
```text
SHARE 1 bob,carol
-> OK Shared place 1 with 2 friend(s)
```
- **Ngay lập tức trên Terminal 3 (`carol` đang online)**, dù `carol` chưa gõ lệnh nào, màn hình tự động hiện:
```text
[THÔNG BÁO] Bạn có 1 địa điểm mới được bạn bè chia sẻ! Gõ SHARED_INBOX để xem.
```
- **Trên Terminal 2 (`bob`)**, đăng nhập lại sẽ nhận thông báo ngay:
```text
LOGIN bob 123456
-> OK Logged in as bob
-> [THÔNG BÁO] Bạn có 1 địa điểm mới được bạn bè chia sẻ! Gõ SHARED_INBOX để xem.
```

### Bước 5: Lưu địa điểm được chia sẻ và thấy dấu hiệu `SHARED`
Trên Terminal 2 (`bob`):
```text
SHARED_INBOX
-> OK 1 (Tổng: 1)
->   [Share #1] Từ: alice | Highlands Coffee (Cửa hàng cà phê) - 123 Lê Lợi | Ghi chú: View đẹp

SHARE_SAVE 1
-> OK Saved as place 3

LIST_PLACES
-> OK 1 (Tổng: 1)
->   #3 | Highlands Coffee | Cửa hàng cà phê | 123 Lê Lợi | Ghi chú: View đẹp | [Bạn bè: alice chia sẻ]
```
Trên Terminal 3 (`carol`), thử bỏ qua chia sẻ:
```text
SHARE_DISMISS 2
-> OK Dismissed share 2
```

### Bước 6: Kiểm tra file log và dữ liệu
```bash
cat data/server.log
cat data/places.txt
cat data/shares.txt
```
Mỗi thao tác đều ghi đủ `[YYYY-MM-DD HH:MM:SS] [LEVEL] IP:port user=... cmd=... result=...`.

### Bước 7: Thử gửi dữ liệu bị cắt nửa dòng và dòng quá dài (>1024 byte)
Chạy lệnh Python sau để gửi một lệnh `WHOAMI` bị cắt làm 2 gói TCP cách nhau 0.2s, theo sau bởi 1 dòng dài 1100 byte:
```bash
python3 -c '
import socket, time
s = socket.create_connection(("127.0.0.1", 8080))
s.sendall(b"LOG")
time.sleep(0.2)
s.sendall(b"IN alice 123456\n")
print(s.recv(1024).decode(), end="")
s.sendall(b"A"*1100 + b"\n")
print(s.recv(1024).decode(), end="")
s.close()
'
```
Output mong đợi:
```text
OK Logged in as alice
ERR 400 Line too long (max 1024 bytes)
```
