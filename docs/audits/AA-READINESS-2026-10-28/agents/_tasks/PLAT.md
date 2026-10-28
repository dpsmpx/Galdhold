# Постановка PLAT

Из `agents/_TASKS.md` (общие правила — `agents/_BRIEF.md`).

## PLAT — платформы, сборки, выпуск

**Область.**

- `platform/` — `android` (18 файлов), `sdl`, `headless`, `services`,
  `system_info`;
- `AndroidManifest.xml`, Java;
- `app/build.gradle`, `gradle/`, CMake;
- `tools/windows/`, `tools/repro/`, `tools/hostcheck/check_version.py`;
- `.github/workflows/build.yml` — не опираться, Р12; но проверить,
  нужен ли.

Документы:

- `docs/WINDOWS_BUILD_INSTRUCTION.md`;
- `docs/audits/WINDOWS_PRODUCT_AUDIT.md`, `DEVICE_BUILDS_REVIEW.md`;
- Р2, Р13, Р14;
- задачи 3.1.4 «Проверка готовности к первому релизу в Steam», 4.6
  «Полноценная нативная поддержка», 3.4.12.

**Вопросы.**

- **Жизненный цикл Android.** Пауза и возврат, поверхность, смена
  конфигурации, нехватка памяти, разрешения, `targetSdk`.
- **Windows.**
  - Режимы экрана, Alt+Tab, DPI, пути пользователя.
  - Удаление, первый запуск.
  - Отчёт о падении, журналы.
- **Steam Playtest.**
  - Что нужно из Steamworks.
  - Геймпад через Steam Input.
  - Чего нет.
- **Версии и подпись.** Номер версии, воспроизводимость, подпись.
- **Право.** `THIRD_PARTY_NOTICES`, лицензия, возрастной рейтинг.
- **Прошлые аудиты.** Открытые пункты прошлых аудитов Windows и
  устройств.

**Соседи.**

| что | кому |
|---|---|
| тесты | TEST |
| сохранения на платформе | SAVE |
