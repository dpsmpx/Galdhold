# ============================================================
# sanitize.sh — санитайзеры hostcheck: одни флаги и настройки для
# run.sh (шаг «Тесты под ASan и UBSan») и quick.sh --sanitize.
# Подключается через source, сам ничего не запускает.
#
# AddressSanitizer ловит выход за границы, обращение к освобождённому,
# утечки (LeakSanitizer), порядок инициализации глобальных;
# UndefinedBehaviorSanitizer — неопределённое поведение: переполнение
# знакового, сдвиги, выравнивание, null, выход за границы массива.
# Обычные проверки этого не видят: ошибка памяти на хосте часто
# «работает», а падает потом на телефоне — в единственном прогоне на
# устройствах перед выпуском (CLAUDE.md), где искать её дороже всего.
#
# -fno-sanitize-recover=all — любое найденное — остановка с ненулевым
# кодом, а не строка в журнале, которую никто не прочтёт.
# vptr из группы undefined выключен явно: исходники собраны без RTTI, а
# проверки логики — с ним, и проверка типа по vptr в проверках потребовала
# бы typeinfo классов игры, которого нет.
# ============================================================
# Исключения — sanitize.ignore: только найденное и записанное в TODO.md.
SAN_FLAGS=(-fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=all
           -fsanitize-ignorelist="$PROJ/tools/hostcheck/sanitize.ignore"
           -fno-omit-frame-pointer -gline-tables-only)
# Свои настройки из окружения дописываются в конец и перекрывают только
# названные: целиком набор не заменить, detect_leaks молча не выключить.
export ASAN_OPTIONS="halt_on_error=1:detect_leaks=1:detect_stack_use_after_return=1:check_initialization_order=1:strict_init_order=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}"
