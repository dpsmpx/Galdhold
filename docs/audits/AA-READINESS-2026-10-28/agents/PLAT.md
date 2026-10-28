# PLAT — платформы, сборки, выпуск
Статус: в работе
Ревизия: b08a9514 · начато: 2026-10-28

## 1. Область и источники

- Код: `app/src/main/cpp/src/platform/` — `android/`, `sdl/`, `headless/`,
  `services/`, `system_info`; `AndroidManifest.xml`, Java.
- Сборка: `app/build.gradle`, `gradle/`, CMake (`app/src/main/cpp/CMakeLists.txt`
  и вложенные), `tools/windows/`, `tools/repro/`,
  `tools/hostcheck/check_version.py`; `.github/workflows/build.yml`
  (не опора, Р12 — проверить, нужен ли).
- Документы: `docs/WINDOWS_BUILD_INSTRUCTION.md`,
  `docs/audits/WINDOWS_PRODUCT_AUDIT.md`, `docs/audits/DEVICE_BUILDS_REVIEW.md`;
  `DECISIONS.md` Р2, Р6, Р12, Р13, Р14; задачи ROADMAP 3.1.4, 4.6, 3.4.12.
- Вопросы: жизненный цикл Android; Windows (режимы экрана, Alt+Tab, DPI,
  пути, удаление, первый запуск, отчёт о падении, журналы); Steam Playtest
  (Steamworks, Steam Input); версии и подпись; право
  (`THIRD_PARTY_NOTICES`, лицензия, рейтинг); открытые пункты прошлых
  аудитов Windows и устройств.

## 2. Покрытие

(заполняется)

## 3. Состояние области

(заполняется)

## 4. Критерии качества (AA) области

(заполняется)

## 5. Находки

(заполняется)

## 6. Связи с другими направлениями

(заполняется)

## 7. Запросы на проверку запуском (для VAL)

(заполняется)

## 8. Документы области — расхождения с кодом

(заполняется)

## 9. Открытые вопросы

(заполняется)

## 10. Журнал работы

- 2026-10-28: прочитаны методика, постановка PLAT; файл создан.
- Осталось: решения Р2/Р6/Р12/Р13/Р14; код `platform/`; манифест, Java;
  Gradle, CMake; `tools/windows`, `tools/repro`, `check_version.py`;
  документы и прошлые аудиты; задачи 3.1.4, 4.6, 3.4.12.
