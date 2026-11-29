# TXMS Native — chặng A

Clean rewrite theo `TXMS-Native-Spec-01-20` và TXMS Native Coding Standard. Chặng A giới hạn ở
build Termux → VPS, bridge Java/Smali, bootstrap bất đồng bộ và Binder IPC với fixture. Pure Condition Engine đã có lõi portable và host tests; JSON/schema parser, Action Engine,
runtime snapshot, hook/patch, crypto và heartbeat thuộc các chặng sau.

## Cấu trúc

| Đường dẫn | Trách nhiệm |
|---|---|
| `Main.cpp` | Adapter của game. Chặng A chỉ khai báo tên adapter. |
| `Source/Bootstrap/` | `InitializeGate` (một bootstrap mỗi tiến trình), `BootstrapMachine` (chính sách thuần, test được trên host), `Bootstrap.cpp` (worker JNI, hàng đợi sự kiện). |
| `Source/Identity/` | Đọc package, versionName, versionCode qua `PackageManager` trên worker; API 26–27 dùng `versionCode`, API 28+ dùng `getLongVersionCode()`. |
| `Source/Numeric/` | Giá trị typed và so sánh chính xác int64/uint64/double hữu hạn, không chuyển integer lớn sang double. Không chốt arithmetic/rounding policy. |
| `Source/RuleEngine/` | Chuẩn bị/validate cây điều kiện, evaluate three-valued logic và chọn rule đầu tiên True; fallback lưu riêng. Chưa nối vào bootstrap. |
| `Source/IPC/` | Phiên bản giao thức IPC, pin Manager (package + SHA-256 chứng thư), handshake. |
| `Source/Bridge/` | `JNI_OnLoad`, cache class/method, đăng ký native method. Chỉ export `JNI_OnLoad`. |
| `Source/Platform/` | Boot clock (`CLOCK_BOOTTIME`), log Debug bị compile-out ở Production, kết thúc tiến trình. |
| `Bridge/` | Java bridge (`TXMS.Bridge.NativeBridge`, `ManagerConnection`), AIDL (`TXMS.IPC`), mẫu lời gọi Smali và mục manifest. |
| `Fixture/` | APK game sạch, Binder test service (Manager giả lập, process riêng) và keystore **chỉ dùng cho test**. |
| `Scripts/` | `Build.sh` (Termux), `VpsBuild.sh`, `SetupVps.sh`, `VerifyPackage.py`, `CheckCompileOut.py`, `Fixture/*`. |
| `Tests/` | `Host/HostTests.cpp` (state machine, gate, trust, identity), `Scripts/ScriptTests.py`, `Scripts/SmokeTests.py`, `Bridge/BridgeGenerationTests.py`. |

## Luồng bootstrap

1. Smali gọi `TXMS.Bridge.NativeBridge.Initialize(Context)` ở `Application.onCreate` và
   `MainActivity.onCreate`. Lần đầu bàn giao Context và tạo worker; các lần sau chỉ trả về.
2. Worker đọc app identity, rồi bind service Manager đã pin. Deadline bootstrap (30 s, tạm thời,
   neo trên `CLOCK_BOOTTIME`) bao trùm identity, bind và handshake; retry/reconnect không reset.
   Một watchdog riêng kết thúc tiến trình nếu worker bị kẹt trong JNI/Binder. Khi bootstrap đạt
   ready trước hạn, worker hủy và join watchdog; ready tại hoặc sau deadline bị từ chối.
3. Mỗi lần `onServiceConnected`, Native kiểm tra package và đúng một chứng thư ký khớp pin.
   Sai → kết thúc tiến trình.
4. Handshake AIDL mang protocol version và identity; Manager kiểm tra UID, package và chứng thư
   của caller, rồi gọi callback `oneway`. Bridge bỏ callback có `Binder.getCallingUid()` khác Manager.
5. Callback hợp lệ → `manager-ready`. Binder death chỉ là mất transport; Android bind lại, Native
   xác minh lại và handshake lại.

## Build từ Termux

```bash
# VPS (một lần): cần cmake, ninja, JDK 17+, python3, curl, unzip
ssh builder@vps 'bash -s' < Scripts/SetupVps.sh
# Termux: cần openssh, tar, python, coreutils
cp Scripts/Remote.conf.example Scripts/Remote.conf   # điền VPS_HOST, VPS_USER, SSH_KEY, REMOTE_DIR
./Scripts/Build.sh                       # debug-online
./Scripts/Build.sh --mode debug-local
./Scripts/Build.sh --mode production
```

Gói đã xác minh nằm ở `Output/<mode>/<build-id>/`, `Output/<mode>/Latest` chứa build-id mới nhất:
`libTXMS.so`, `smali/`, `Integration/InitCall.smali`, `Integration/ManifestEntries.xml`,
`BuildReport.json` (mode, ABI, min API, toolchain, pin Manager, checksum từng file).
Termux so checksum report với giá trị VPS in ra qua ssh, rồi so từng file trước khi `mv` vào
`Output/`. Build lỗi không động vào gói cũ. Mã thoát: 2 tham số/config, 10 kết nối, 20 upload,
30 build VPS, 40 tải về, 50 xác minh.

Toolchain ghim: NDK r27c (27.2.12479018), build-tools 34.0.0, platform 34, apktool 2.10.0 (SHA-256
trong `SetupVps.sh`). `javac` và `cmake` được ghi vào report.

## Demo fixture

```bash
./Scripts/Fixture/BuildFixtureApks.sh               # game sạch + Manager + Manager ký key lạ
./Scripts/Fixture/RunDemo.sh --package Output/debug-online/$(cat Output/debug-online/Latest)
./Scripts/Fixture/RunDemo.sh --package Output/production/$(cat Output/production/Latest) --scenario happy
```

Khi đã có thiết bị arm64 API 26 trở lên, có thể chạy smoke `happy` riêng:

```bash
ANDROID_SERIAL=<serial> ./Scripts/Fixture/RunDemo.sh --smoke --check-device
ANDROID_SERIAL=<serial> ./Scripts/Fixture/RunDemo.sh --smoke --package Output/debug-online/$(cat Output/debug-online/Latest)
```

`--check-device` chỉ đọc ABI/API/fingerprint, không cần gói build và không cài APK.
`--smoke` chỉ chạy `happy`, ghi kết quả tại `Output/Smoke/<build-id>/`; yêu cầu gói
Debug Online hoặc Production. Lệnh không có `--smoke` vẫn bắt buộc API 26, kể cả
`--scenario happy`. Smoke trên API mới chưa hoàn tất nghiệm thu đầy đủ API 26 hay ma trận Android.

`RunDemo.sh` ráp APK từ `FixtureGame-Clean.apk` + đúng `libTXMS.so`/Smali của gói (verify lại trước
khi ráp), cài cùng Manager, rồi kiểm tra từ logcat các kịch bản `happy`, `reconnect`,
`manager-missing`, `rogue-manager`. Kết quả ở `Output/Demo/<build-id>/`.

## Test

```bash
cmake -S . -B Build/Host -G Ninja -DTXMS_HOST_TESTS=ON && cmake --build Build/Host && ctest --test-dir Build/Host --output-on-failure
python3 Tests/Bridge/BridgeGenerationTests.py
python3 Tests/Scripts/SmokeTests.py
TXMS_TEST_PACKAGE_DEBUG=... TXMS_TEST_PACKAGE_PRODUCTION=... TXMS_TEST_READELF=... \
TXMS_TEST_REMOTE_CONFIG=Scripts/Remote.conf python3 Tests/Scripts/ScriptTests.py
```

Host watchdog test dùng tiến trình con với worker bị chặn, kiểm tra exit reason và các ca
ready trước/tại deadline, hủy timer và join thread. Java bridge test dùng SDK/AIDL doubles,
chỉ thay ba JNI forwarding declarations trong bản copy tạm. Hai nhóm này chưa chứng minh
hành vi Binder thật hoặc sleep/resume trên Android; cần chạy thêm stalled-service fixture
và ma trận thiết bị khi có môi trường Android.

## Pure Condition Engine

`ConditionExpression` là đầu vào typed cho bước chuẩn bị, chưa phải JSON parser. `Prepare`
kiểm tra 10 operators, operand count/validity, khoảng đóng, Context index đã khai báo và
logical shape. Root của cây compiled có depth 1; mỗi child expression cộng 1, kể cả leaf;
depth 32 hợp lệ, 33 bị từ chối. Parser JSON về sau phải tự mô tả cách ánh xạ nesting sang cây.

`Evaluate` chỉ dùng enum, index và operand đã chuẩn bị; thiếu Context hoặc giá trị không
hữu hạn trả Unknown. AND/OR/NOT tuân three-valued logic, short circuit tại False/True.
Provider chịu trách nhiệm Local → Global → Unknown và đồng bộ Global; lõi điều kiện chưa
cài đặt Context storage. `base` là đầu vào riêng, không dùng Context index.

`PreparedRuleConditions` yêu cầu đúng một literal empty condition ở cuối và lưu fallback
riêng. Conditional False/Unknown bị bỏ qua, chỉ True chọn rule đầu tiên; fallback-only
không đọc Context. Module chỉ trả ID, chưa chạy action hoặc publish snapshot. Validation
trùng ID hiện chỉ trong danh sách được chuẩn bị; schema parser phải kiểm tra toàn revision.

Numeric comparisons giữ chính xác integer, gồm mixed signed/unsigned và integer/double.
Double NaN/infinity không hợp lệ; integer/double dùng range guards và phần nguyên/phân số
để tránh lossy coercion. Điều này không quyết định mixed arithmetic, rounding của Action
Engine, wire encoding hay ABI adapter. Chuẩn bị thất bại giữ nguyên chương trình trước đó.
Host tests kiểm tra truth tables, short circuit, depth, fallback, precision boundaries và
không cấp phát heap qua 10.000 lượt Evaluate/SelectRule. Không có mutex hoặc I/O trong evaluator.

## Còn mở trong phạm vi chặng A

- Deadline bootstrap 30 s là giá trị tạm, chốt sau khi đo cold start trên thiết bị thật.
- Pin Manager mặc định trỏ tới fixture (`TXMS_MANAGER_*` trong CMake); Manager thật cần giá trị
  phát hành riêng. Chính sách xoay chứng thư Manager chưa có.
- Field encoding AIDL là bản tối thiểu cho handshake, protocol version 1.
- `javac`/`cmake` mới được ghi nhận, chưa ghim cứng phiên bản.
