# ساخت فایل نصبی VAHID Arranger

## با GitHub (ساده‌ترین راه)
1. محتوای همین پوشه (همراه پوشه‌ی `.github`) را در مخزن GitHub خود بگذارید.
2. در تب **Actions** اجرای `build` را باز کنید و تا تیک سبز صبر کنید.
3. پایین صفحه، `VAHID-Arranger-Setup` را دانلود کنید، از حالت فشرده خارج کنید و اجرا کنید.

## روی ویندوز خودتان
لازم است: Visual Studio 2022 (بخش C++)، CMake، Git و Inno Setup 6.

```
cmake -B build -A x64
cmake --build build --config Release --parallel
"C:\Program Files (x86)\Inno Setup 6\ISCC.exe" installer\SAHRA.iss
```
فایل نصبی در `installer\output` ساخته می‌شود.

## بار اول
1. دکمه‌ی `AUDIO / MIDI`: کارت صدا را انتخاب کنید. برای تأخیر کم، `Windows Audio (Low Latency)` را امتحان کنید و بافر را ۲۵۶ یا کمتر بگذارید.
2. دکمه‌ی `SCAN`: سازهای VST3 پیدا می‌شوند.
