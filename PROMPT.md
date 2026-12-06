# LATCH — Master Build Prompt

Bu doküman, **LATCH** (Native Windows File Lock Inspector & Unlocker) uygulamasını sıfırdan, tek parça ve sıfır dış bağımlılıkla üretebilmek için hazırlanmış tam spesifikasyon promptudur.

---

## Prompt (TR / EN Ready Specification)

> **Rol:** Kıdemli Windows sistem programcısı ve Direct2D arayüz tasarımcısı.
> **Hedef:** Windows'ta *"Bu dosya başka bir programda açık olduğu için eylem gerçekleştirilemiyor"* sorununu saniyeler içinde çözen, **tek çalıştırılabilir (.exe)**, **sıfır dış bağımlılıklı**, **C++17 + Win32 + Direct2D + DirectWrite + WIC + Windows Restart Manager API (`rstrtmgr.dll`)** tabanlı masaüstü uygulaması **LATCH**'i sıfırdan eksiksiz inşa et.
>
> ### 1. Mimari & Sıfır Bağımlılık Kuralları
> - **Dil & Derleyici:** Modern C++17. Hem **MSVC (`cl.exe`)** hem **MinGW-w64 (`g++`)** ile tek komutla (`build.bat` ve `CMakeLists.txt`) derlenebilmeli.
> - **Sıfır Harici Kütüphane:** Qt, Electron, WebView2, .NET, ImGui, SDL, OpenSSL, nlohmann/json veya üçüncü parti DLL **kesinlikle yasak**. Sadece standart Windows sistem DLL'leri (`d2d1`, `dwrite`, `dwmapi`, `windowscodecs`, `ole32`, `shell32`, `rstrtmgr`, `psapi`, `advapi32`, `user32`, `gdi32`, `kernel32`) + UCRT.
> - **MinGW Manifest Kuralı:** `res/app.rc` (MSVC için icon + manifest) ve `res/icon.rc` (MinGW için yalnızca icon — MinGW'nin otomatik `default-manifest.o` çakışmasını önler) ayrı tutulmalı.
> - **Güvenli Metin Biçimlendirme:** MSVC ve MinGW UCRT `swprintf` `%s` / `%ls` farkından kaçınmak için geniş karakter string birleştirmede `std::wstring` veya açık `%ls` kullanılmalı.
>
> ### 2. Çekirdek Özellikler (`src/core/`)
> 1. **Windows Restart Manager Tarayıcı (`lock_scanner.{h,cpp}`):**
>    - `RmStartSession` → `RmRegisterResources` → `RmGetList` → `RmEndSession` akışıyla hem **tek dosya** hem **özyinelemeli klasör** taraması (256 dosya güvenli sınırı + tarama süresi ölçümü).
>    - Ek olarak `CreateFileW(..., DELETE, 0, ...)` özel kilit probu: Restart Manager kullanıcı oturumunda sonuç döndürmese bile yükseltilmiş/çekirdek kilidi olup olmadığını ayırt edebilmeli.
>    - Her kilitleyen işlem için: PID, başlangıç zamanı, dost uygulama/hizmet adı, yürütülebilir dosya adı (`Code.exe`), tam `.exe` yolu (`QueryFullProcessImageNameW`), RAM kullanımı (`GetProcessMemoryInfo`), tür sınıflandırması (`Application`, `Service`, `Explorer`, `CriticalSystem`), klasör taramalarında örnek kilitli alt dosya.
>    - **Kritik Sistem Koruması:** `System`, `csrss.exe`, `smss.exe`, `wininit.exe`, `winlogon.exe`, `services.exe`, `lsass.exe`, `svchost.exe`, `dwm.exe` vb. işlemler kesinlikle otomatik veya zorla kapatılmaya karşı korumalı olmalı (`canSafelyClose = false`).
> 2. **Güvenli Kilit Açma & Dosya Aksiyonları (`unlock_actions.{h,cpp}`):**
>    - **Graceful Close (`WM_CLOSE`):** İşlemin tüm üst düzey pencerelerine `PostMessageW(WM_CLOSE)` gönderip belirtilen süre içinde temiz kapanmayı bekler (veri kaybını önler).
>    - **Force Terminate:** Sadece `canSafelyClose == true` işlemler için kullanıcı onaylı `TerminateProcess`.
>    - **Geri Dönüşüm Kutusu (`SHFileOperationW` + `FOF_ALLOWUNDO`)** ve sürücü kökü (`C:\`) korumalı **Kalıcı Silme**.
>    - **Explorer Sağ Tık Menüsü (`HKCU\Software\Classes\*\shell\LATCH` ve `Directory\shell\LATCH`):** Yönetici izni gerektirmeden tek tıkla ekleme/kaldırma.
>    - Modern Windows `IFileDialog` dosya/klasör seçicileri, Explorer'da konum gösterme (`explorer /select,`) ve panoya kopyalama.
> 3. **Ayarlar & Çoklu Dil (`i18n.h`, `json.{h,cpp}`):**
>    - Sıfır bağımlılıklı UTF-8 JSON ayrıştırıcı/yazıcı (tam Türkçe karakter desteği + taşma korumalı `AsInt`).
>    - `%LOCALAPPDATA%\LATCH\settings.json`: Dil (`auto`/`tr`/`en`), UI ölçeği (`0.80`–`1.30`, `NaN`/`Inf` korumalı), canlı izleme, ilk tur durumu ve son 8 hedef yolu.
>
> ### 3. Tasarım, Ekran-Hz Uyumlu Animasyonlar & Direct2D Arayüz (`src/ui/`)
> - **Özgün Estetik Kimlik — *Swiss Machined Tool / Precision Caliper*:** Klişe AI koyu lacivert/neon tasarım yerine sıcak karbon-tungsten ve fırçalanmış grafit yüzeyler (`#141312` / `#1B1A18` / `#100F0E`), 1px keskin ayraçlar (`#2C2925`), kemik-fildişi tipografi (`#EDE9E2`), endüstriyel sinyal kırmızısı (`#E04F2E`), oksit adaçayı (`#4AA36E`) ve pirinç vurgusu (`#C99A49`).
> - **Ekran Tazeleme Hızına (60–360 Hz) Kilitli Animasyon Motoru:** `QueryMonitorRefreshHz` (`EnumDisplaySettingsW` + `DwmGetCompositionTimingInfo`) + `WM_MOVE` monitör takibi + `D2D1_PRESENT_OPTIONS_NONE` DWM VSync güdümlü `WM_PAINT` + `QueryPerformanceCounter` kare hızından bağımsız üstel yay sönümleme (`StepApproach`) — tüm hover, anahtar kayması, kinetik kaydırma, tarama açılışı, toast ve Hızlı Tur spotlight geçişleri 60/120/144/165/240/360 Hz'de pürüzsüz çalışır, durgunlukta %0 CPU'ya iner.
> - **Mühendislik Tezgahı Yerleşimi:** Üst başlık çubuğu (`TR/EN`, `%80–%130` ölçek, canlı Hz göstergesi, `?`), tam genişlikte üst Hedef & Komut şeridi (gömülü yol yuvası + LED kilit rozeti + Son Hedef çipleri + Canlı 1.5s & Explorer Sağ Tık anahtarları), tam genişlikte monospaced `PID`/`BELLEK`/`TÜR` sütunlu teknik işlem tablosu ve alt aksiyon rıhtımı.
> - **Özel Direct2D Modal Diyaloglar (`themed_dialogs.{h,cpp}`):** Native `MessageBox` yerine Noir Forge temalı bilgi ve tehlike onay pencereleri.
> - **4 Adımlı Etkileşimli Hızlı Tur (Quick Tour):** İlk açılışta ve `?` butonuyla gösterilen spotlight rehberi.
> - **Çok Çözünürlüklü Özel İkon (`res/latch.ico`):** 16–256px 6 katmanlı PNG-in-ICO özel uygulama ikonu.
>
> ### 4. Headless CLI & Doğrulama (`src/main.cpp`, `src/core/selftest.cpp`)
> - `LATCH.exe [path]` → GUI (isteğe bağlı doğrudan hedef inceleme).
> - `LATCH.exe --check <path>` → Kilit kontrolü (çıkış kodu `0`=kilitsiz, `1`=kilitli, `2`=bulunamadı).
> - `LATCH.exe --unlock <path>` → Kritik olmayan kilitleyen uygulamaları güvenle kapat.
> - `LATCH.exe --render-preview <png>` → WIC Direct2D offscreen hedefiyle gerçek `docs/preview.png` üret.
> - `LATCH.exe --selftest <dir>` → Gerçek alt işlem (`--hold-lock`) başlatarak Windows Restart Manager dosya + klasör kilit tespiti, sonlandırma sonrası kilit açılma doğrulaması, kritik işlem koruması, sürücü kökü silme engeli, HKCU sağ tık kaydı ve Direct2D önizleme testlerini çalıştırıp `selftest_report.txt` yazar.
> - **Teslim Kriterleri:** Sıkı `g++` uyarı bayraklarıyla (`-Wall -Wextra -Wshadow ...`) 0 uyarı, `cppcheck` 0 uyarı, `%100 PASS` self-test, `objdump -p` ile sıfır harici DLL doğrulaması ve canlı GUI smoke testi.
