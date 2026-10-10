# ============================================================
# sanitize.sh — санитайзеры hostcheck: одни флаги и настройки для
# hostcheck.sh (шаг «Тесты под ASan и UBSan», ключ --tsan) и quick.sh
# --sanitize и --tsan. Подключается через source, сам ничего не
# запускает; sanitizer_probe, sanitizer_check_objects, tsan_probe и
# tsan_check_objects зовут quick.sh и hostcheck.sh.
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
# названные: целиком набор не заменить. Выключенное оттуда (например,
# detect_leaks=0) ловит sanitizer_probe ниже — шаг падает, а не идёт
# вхолостую.
export ASAN_OPTIONS="halt_on_error=1:detect_leaks=1:detect_stack_use_after_return=1:check_initialization_order=1:strict_init_order=1${ASAN_OPTIONS:+:$ASAN_OPTIONS}"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1${UBSAN_OPTIONS:+:$UBSAN_OPTIONS}"

# ---- проверка самих санитайзеров ----
#
# Санитайзер ловит и останавливает: проба нарочно делает три ошибки —
# выход за границу кучи (ASan), переполнение знакового (UBSan), утечку
# (LeakSanitizer), — и каждая обязана завершить её ненулевым кодом со
# своим отчётом. Проба «программа собралась» этого не видела: потерянный
# флаг или ASAN_OPTIONS=detect_leaks=0 из окружения — и шаг шёл
# зелёным, ничего не проверяя. $1 — каталог для пробы.
sanitizer_probe() {
    local dir="$1" k want
    mkdir -p "$dir"
    # Утечка — в своей функции, а её кадр затирается: LeakSanitizer ищет
    # указатели в стеке консервативно, и брошенный в main указатель он
    # находил в старом кадре и утечкой не считал.
    cat > "$dir/san-probe.cpp" <<'PROBE'
__attribute__((noinline)) static void leak() { int* volatile p = new int[4]; p[0] = 1; }
__attribute__((noinline)) static void scrub() {
    volatile char b[8192];
    for (int i = 0; i < 8192; ++i) b[i] = 0;
}
int main(int argc, char** argv) {
    const char k = argc > 1 ? argv[1][0] : '-';
    if (k == 'a') { int* volatile p = new int[4]; p[4] = 1; delete[] p; }
    if (k == 'u') { volatile int a = 2147483647; volatile int b = a + argc; (void)b; }
    if (k == 'l') { leak(); scrub(); }
    return 0;
}
PROBE
    if ! "${CXX:-clang++}" "${SAN_FLAGS[@]}" -O0 -o "$dir/san-probe" "$dir/san-probe.cpp" \
            2> "$dir/san-probe.err"; then
        echo "✗ Нет рантайма санитайзеров clang (apt-get install libclang-rt-dev):"
        head -3 "$dir/san-probe.err" | sed 's/^/    /'
        return 1
    fi
    if ! "$dir/san-probe" > "$dir/san-probe.out" 2>&1; then
        echo "✗ Проба санитайзеров падает и без ошибки:"
        head -5 "$dir/san-probe.out" | sed 's/^/    /'
        return 1
    fi
    for k in "a|AddressSanitizer: heap-buffer-overflow" \
             "u|runtime error: signed integer overflow" \
             "l|LeakSanitizer: detected memory leaks"; do
        want="${k#*|}"
        if "$dir/san-probe" "${k%%|*}" > "$dir/san-probe.out" 2>&1 ||
           ! grep -q "$want" "$dir/san-probe.out"; then
            echo "✗ Санитайзер не остановил пробу «$want» — шаг шёл бы вхолостую"
            echo "    ASAN_OPTIONS=$ASAN_OPTIONS"
            echo "    UBSAN_OPTIONS=$UBSAN_OPTIONS"
            head -5 "$dir/san-probe.out" | sed 's/^/    /'
            return 1
        fi
    done
}

# Объекты под санитайзерами правда инструментированы: каждый ссылается
# на __asan_init (конструктор модуля ASan), и большинство — на
# обработчики UBSan. Флаг, потерянный по дороге, дал бы программу с
# рантаймом, но без проверок в коде — и снова зелёный шаг.
#
# UBSan смотрится в объектах, а не в программе: рантайм ASan линкуется
# целиком и сам определяет все __ubsan_handle_*, так что в программе
# они есть и без UBSan в коде. Требовать их от каждого объекта нельзя:
# в объекте без проверяемых операций их законно нет (4 октября 2026 —
# 9 из 218), поэтому порог — половина объектов: выпавший из
# компиляции UBSan даёт ноль.
# $1 — программа, дальше — её объекты из исходников (без заглушек на C).
sanitizer_check_objects() {
    local bin="$1"; shift
    local bare ub
    bare=$(comm -23 <(printf '%s\n' "$@" | sort -u) \
                    <(nm -u -A "$@" 2>/dev/null | grep ' __asan_init$' | cut -d: -f1 | sort -u))
    if [ -n "$bare" ]; then
        echo "✗ Объекты без инструментирования ASan ($(echo "$bare" | wc -l)):"
        echo "$bare" | head -5 | sed "s|^|    |"
        return 1
    fi
    ub=$(nm -u -A "$@" 2>/dev/null | grep ' __ubsan_handle_' | cut -d: -f1 | sort -u | wc -l)
    if [ $((ub * 2)) -lt $# ]; then
        echo "✗ На обработчики UBSan ссылаются $ub объектов из $# — UBSan выпал из компиляции"
        echo "    (программа $bin их всё равно содержит: их приносит рантайм ASan)"
        return 1
    fi
}

# ============================================================
# ThreadSanitizer — гонки данных: два потока без порядка между ними
# трогают одну память, и хотя бы один пишет. Планировщик задач
# (core/job_system) крутит подгрузку и меширование чанков, генерацию и
# сохранение в своих потоках; гонка на хосте почти всегда «работает», а
# на телефоне с другим числом ядер и порядком памяти ARM — портит мир
# или падает раз в час. TSan не сочетается с ASan, поэтому — свой ключ:
# quick.sh --tsan и hostcheck.sh --tsan, объекты — в build/quick-tsan.
#
# halt_on_error=1 — первая же гонка останавливает программу с ненулевым
# кодом, а не остаётся строкой в журнале (как -fno-sanitize-recover у
# ASan). Исключения — tsan.ignore (-fsanitize-ignorelist): только
# найденное и записанное в TODO.md.
# ============================================================
TSAN_FLAGS=(-fsanitize=thread -fsanitize-ignorelist="$PROJ/tools/hostcheck/tsan.ignore"
            -fno-omit-frame-pointer -gline-tables-only)
export TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1:history_size=4${TSAN_OPTIONS:+:$TSAN_OPTIONS}"

# Проба: гонка двух потоков на простом int обязана остановить её с
# отчётом «data race», а та же работа под мьютексом — пройти. Иначе
# рантайма нет, флаг потерян или TSAN_OPTIONS из окружения выключили
# отчёты (report_bugs=0) — и шаг шёл бы вхолостую. Третий случай —
# ожидание через shared_timed_mutex::try_lock_for, как в ~VoxelWorld:
# с переходником tsan_clocklock.c оно обязано пройти без отчёта; без
# него TSan из LLVM 18 захвата не видит и сообщает о гонке, которой нет.
# $1 — каталог для пробы.
tsan_probe() {
    local dir="$1"
    mkdir -p "$dir"
    cat > "$dir/tsan-probe.cpp" <<'PROBE'
#include <atomic>
#include <chrono>
#include <mutex>
#include <shared_mutex>
#include <thread>
static int shared = 0;
static std::mutex m;
static std::shared_timed_mutex rw;
static std::atomic<int> stage{0};
int main(int argc, char** argv) {
    if (argc > 1 && argv[1][0] == 't') {
        // Порядок — только через rwlock: флаг stage — relaxed, а для TSan
        // relaxed ничего не упорядочивает.
        std::thread t([] {
            { std::shared_lock<std::shared_timed_mutex> l(rw); shared = 1; }
            stage.store(1, std::memory_order_relaxed);
            while (stage.load(std::memory_order_relaxed) != 2) {}
        });
        while (stage.load(std::memory_order_relaxed) != 1) {}
        {
            std::unique_lock<std::shared_timed_mutex> l(rw, std::defer_lock);
            if (!l.try_lock_for(std::chrono::seconds(5))) return 1;
            shared += 1;
        }
        stage.store(2, std::memory_order_relaxed);
        t.join();
        return shared == 2 ? 0 : 1;
    }
    const bool race = argc > 1 && argv[1][0] == 'r';
    auto work = [&] {
        for (int i = 0; i < 1000; ++i) {
            if (race) { ++shared; }
            else { std::lock_guard<std::mutex> l(m); ++shared; }
        }
    };
    std::thread a(work), b(work);
    a.join(); b.join();
    return shared > 0 ? 0 : 1;
}
PROBE
    if ! "${CC:-clang}" -c -O1 -o "$dir/tsan-clocklock.o" \
            "$PROJ/tools/hostcheck/tsan_clocklock.c" 2> "$dir/tsan-probe.err" ||
       ! "${CXX:-clang++}" "${TSAN_FLAGS[@]}" -O1 -o "$dir/tsan-probe" "$dir/tsan-probe.cpp" \
            "$dir/tsan-clocklock.o" -lpthread 2>> "$dir/tsan-probe.err"; then
        echo "✗ Нет рантайма ThreadSanitizer clang (apt-get install libclang-rt-dev):"
        head -3 "$dir/tsan-probe.err" | sed 's/^/    /'
        return 1
    fi
    if ! "$dir/tsan-probe" > "$dir/tsan-probe.out" 2>&1; then
        echo "✗ Проба ThreadSanitizer падает и без гонки:"
        head -5 "$dir/tsan-probe.out" | sed 's/^/    /'
        return 1
    fi
    if "$dir/tsan-probe" r > "$dir/tsan-probe.out" 2>&1 ||
       ! grep -q "ThreadSanitizer: data race" "$dir/tsan-probe.out"; then
        echo "✗ ThreadSanitizer не остановил пробу с гонкой — шаг шёл бы вхолостую"
        echo "    TSAN_OPTIONS=$TSAN_OPTIONS"
        head -5 "$dir/tsan-probe.out" | sed 's/^/    /'
        return 1
    fi
    if ! "$dir/tsan-probe" t > "$dir/tsan-probe.out" 2>&1; then
        echo "✗ ThreadSanitizer не видит ожидания через try_lock_for — переходник"
        echo "  tsan_clocklock.c не сработал, и ~VoxelWorld пошёл бы ложной гонкой:"
        grep -m3 -E "ThreadSanitizer|#[0-9] " "$dir/tsan-probe.out" | sed 's/^/    /'
        return 1
    fi
}

# Каждый объект из исходников правда инструментирован TSan: ссылается на
# __tsan_init (конструктор модуля). Флаг, потерянный по дороге, дал бы
# программу с рантаймом, но без проверок в коде — зелёный шаг вхолостую.
# Аргументы — объекты (без заглушек на C).
tsan_check_objects() {
    local bare
    bare=$(comm -23 <(printf '%s\n' "$@" | sort -u) \
                    <(nm -u -A "$@" 2>/dev/null | grep ' __tsan_init$' | cut -d: -f1 | sort -u))
    if [ -n "$bare" ]; then
        echo "✗ Объекты без инструментирования TSan ($(echo "$bare" | wc -l)):"
        echo "$bare" | head -5 | sed "s|^|    |"
        return 1
    fi
}
