#!/usr/bin/env python3
"""Сверяет вызовы NDK с минимальным уровнем Android API.

Хост-проверка компилирует код обычным clang с заглушками, поэтому
атрибуты доступности из настоящих заголовков NDK до неё не доходят.
Из-за этого на устройство дважды уехали ошибки, которых на хосте не
видно:

  * ALooper_pollAll — помечен недоступным начиная с NDK r27;
  * AAudio_* — появился в API 26, а минимум проекта 24: приложение на
    Android 7 не запускалось бы вовсе.

Скрипт разбирает исходники (без комментариев и строк, чтобы не
цепляться за упоминания в тексте), находит вызовы функций NDK и
сверяет их с таблицей ниже. Незнакомая функция — тоже ошибка: её
уровень нужно выяснить и записать, а не узнавать на телефоне.

Вторая половина — требования магазина к сборке (check_store): сборку
APK hostcheck не делает, а откат этих строк виден только в Play
Console или на телефоне с Android 16:

  * targetSdk не ниже STORE_TARGET_SDK, compileSdk не ниже targetSdk;
  * страницы памяти 16 КБ: NDK r28+ (выравнивает сам) и флаги линкера
    в CMake на случай старого NDK; AGP не ниже 8.5.1 — он выравнивает
    несжатые .so в APK на 16 КБ;
  * манифест: appCategory="game" (API 36 на больших экранах не трогает
    ориентацию игры) и enableOnBackInvokedCallback="true", а активность
    движка ловит «Назад» обратным вызовом: с API 36 KEYCODE_BACK не
    приходит;
  * applicationId — одна точка (DECISIONS.md, Р20): `appId` в
    gradle.properties вида com.dpsmpx.<имя>, игра и полигон берут его
    оттуда, а не пишут своей строкой;
  * резервная копия игры (check_backup; решение автора 25 октября 2026,
    аудит ИБ, Б5): сохранения и настройки — в копии, журнал и отчёт о
    падении — нет; правила — и для Android 12+, и для старых;
  * у каждого native-метода Java игры и движка — функция JNI в C++
    (check_jni): иначе падение при первом вызове, а не при сборке.

Собранный APK проверяет check_apk.py (build_gradle.sh зовёт её после
сборки); её самопроверка идёт здесь.
"""
import os
import re
import sys
import xml.etree.ElementTree as ET

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'src')
# Минимальный API — minSdk сборки: у игры и у полигона он свой, а
# код движка идёт в оба APK, поэтому сверяемся с меньшим.
GRADLE_FILES = [os.path.join(PROJ, 'app', 'build.gradle'),
                os.path.join(PROJ, 'polygon', 'android', 'build.gradle')]

OBSOLETE = 'obsolete'

# Минимальный уровень API для каждой функции NDK.
API_LEVEL = {
    # Ассеты
    'AAssetManager_open': 9, 'AAssetManager_fromJava': 9,
    'AAssetManager_openDir': 9, 'AAssetDir_getNextFileName': 9,
    'AAssetDir_close': 9,
    'AAsset_close': 9, 'AAsset_getBuffer': 9, 'AAsset_getLength': 9,
    'AAsset_getLength64': 13, 'AAsset_read': 9, 'AAsset_seek': 9,
    'AAsset_getRemainingLength': 9,
    # Ввод
    'AInputEvent_getType': 9, 'AInputEvent_getSource': 9,
    'AInputEvent_getDeviceId': 9,
    'AKeyEvent_getAction': 9, 'AKeyEvent_getKeyCode': 9,
    'AKeyEvent_getMetaState': 9, 'AKeyEvent_getRepeatCount': 9,
    'AMotionEvent_getAction': 9, 'AMotionEvent_getAxisValue': 13,
    'AMotionEvent_getEventTime': 9, 'AMotionEvent_getPointerCount': 9,
    'AMotionEvent_getPointerId': 9, 'AMotionEvent_getX': 9,
    'AMotionEvent_getY': 9, 'AMotionEvent_getPressure': 9,
    'AInputQueue_getEvent': 9, 'AInputQueue_finishEvent': 9,
    'AInputQueue_preDispatchEvent': 9,
    # Цикл событий
    'ALooper_prepare': 9, 'ALooper_pollOnce': 1,
    'ALooper_pollAll': OBSOLETE,
    'ALooper_addFd': 9, 'ALooper_removeFd': 9, 'ALooper_wake': 9,
    # Окно и активность
    'ANativeActivity_finish': 9, 'ANativeActivity_setWindowFlags': 9,
    'ANativeActivity_showSoftInput': 9, 'ANativeActivity_hideSoftInput': 9,
    'ANativeWindow_acquire': 9, 'ANativeWindow_release': 9,
    'ANativeWindow_getWidth': 9, 'ANativeWindow_getHeight': 9,
    'ANativeWindow_getFormat': 9, 'ANativeWindow_setBuffersGeometry': 9,
    'ANativeWindow_lock': 9, 'ANativeWindow_unlockAndPost': 9,
    'ANativeWindow_fromSurface': 9,
    'ANativeWindow_setBuffersTransform': 26,
    'ANativeWindow_setFrameRate': 30,
    # Конфигурация
    'AConfiguration_new': 9, 'AConfiguration_delete': 9,
    'AConfiguration_fromAssetManager': 9, 'AConfiguration_getDensity': 9,
    'AConfiguration_getOrientation': 9,
    # Прочее, чего в проекте пока нет, но что легко утащить по привычке
    'AChoreographer_getInstance': 24,
    'AChoreographer_postFrameCallback': 24,
    'AChoreographer_postFrameCallback64': 29,
    'AHardwareBuffer_allocate': 26, 'AHardwareBuffer_release': 26,
    'ATrace_beginSection': 23, 'ATrace_endSection': 23,
    'APerformanceHint_getManager': 33,
    'ASensorManager_getInstance': 9,
    # AAudio: API 26. В проекте берётся через dlopen/dlsym, поэтому
    # прямых вызовов быть не должно — иначе .so не загрузится на
    # Android 7.0/7.1 и приложение не стартует вовсе.
    'AAudio_createStreamBuilder': 26, 'AAudio_convertResultToText': 26,
    'AAudioStreamBuilder_setDirection': 26,
    'AAudioStreamBuilder_setPerformanceMode': 26,
    'AAudioStreamBuilder_setFormat': 26,
    'AAudioStreamBuilder_setChannelCount': 26,
    'AAudioStreamBuilder_setSampleRate': 26,
    'AAudioStreamBuilder_setDataCallback': 26,
    'AAudioStreamBuilder_setErrorCallback': 26,
    'AAudioStreamBuilder_openStream': 26,
    'AAudioStreamBuilder_delete': 26,
    'AAudioStream_requestStart': 26, 'AAudioStream_requestStop': 26,
    'AAudioStream_close': 26, 'AAudioStream_getSampleRate': 26,
    'AAudioStream_getChannelCount': 26, 'AAudioStream_getFramesPerBurst': 26,
    # Журнал
    '__android_log_print': 3, '__android_log_write': 3,
    '__android_log_vprint': 3, '__android_log_assert': 3,
}

# Семейства функций NDK. Всё, что начинается с этих префиксов и
# вызывается как функция, обязано быть в таблице.
FAMILY = re.compile(
    r'\b((?:AAsset|AAudio|AInput|AKey|ALooper|AMotion|ANative|AConfiguration'
    r'|ASensor|AChoreographer|AHardwareBuffer|ASurface|AMidi|ATrace|AFont'
    r'|APerformanceHint)[A-Za-z0-9_]*|__android_log_[a-z]+)\s*\(')


def strip_noise(text):
    """Убирает строки и комментарии: упоминание в тексте — не вызов."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c == '/' and i + 1 < n and text[i + 1] == '/':
            i = text.find('\n', i)
            if i < 0:
                break
        elif c == '/' and i + 1 < n and text[i + 1] == '*':
            end = text.find('*/', i + 2)
            i = n if end < 0 else end + 2
        elif c in '"\'':
            quote, i = c, i + 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == '\\' else 1
            i += 1
        else:
            out.append(c)
            i += 1
    return ''.join(out)


def min_api():
    levels = []
    for path in GRADLE_FILES:
        with open(path, encoding='utf-8') as f:
            m = re.search(r'^\s*minSdk\s+(\d+)', f.read(), re.M)
        if not m:
            return 0
        levels.append(int(m.group(1)))
    return min(levels)


# Библиотеки, которых не должно быть в target_link_libraries: они
# появились позже минимального API, и запись DT_NEEDED на них делает
# .so незагружаемым — приложение не стартует вовсе, ещё до main.
LATE_LIBS = {'aaudio': 26, 'mediandk': 21, 'nativewindow': 26,
             'sync': 26, 'camera2ndk': 24}


def check_linked_libs(target):
    path = os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'CMakeLists.txt')
    with open(path, encoding='utf-8') as f:
        text = re.sub(r'#[^\n]*', '', f.read())
    bad = []
    for block in re.findall(r'target_link_libraries\s*\((.*?)\)', text, re.S):
        for word in block.split():
            level = LATE_LIBS.get(word.strip('"'))
            if level is not None and level > target:
                bad.append('лишняя зависимость lib%s.so: она появилась в API %d, '
                           'а минимум проекта %d' % (word, level, target))
    return bad


# Google Play: с 31 августа 2026 новые приложения и обновления —
# targetSdk 36 (developer.android.com/google/play/requirements/target-sdk,
# сверено 3 октября 2026). Поднять, когда Play поднимет требование.
STORE_TARGET_SDK = 36
# NDK, начиная с которого .so выровнены на 16 КБ без флагов.
NDK_16K_DEFAULT = 28
# AGP, начиная с которого несжатые .so в APK выровнены на 16 КБ.
AGP_16K_MIN = (8, 5, 1)
PAGE_FLAG = '-Wl,-z,max-page-size=16384'
CMAKE_FILES = [os.path.join(PROJ, 'app', 'src', 'main', 'cpp', 'CMakeLists.txt'),
               os.path.join(PROJ, 'polygon', 'CMakeLists.txt')]
MANIFESTS = [os.path.join(PROJ, 'app', 'src', 'main', 'AndroidManifest.xml'),
             os.path.join(PROJ, 'polygon', 'android', 'AndroidManifest.xml')]
ENGINE_ACTIVITY = os.path.join(SRC, 'platform', 'android', 'java', 'voxel', 'engine',
                               'EngineActivity.java')


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


def check_store():
    """Требования магазина к сборке; список расхождений."""
    bad = []
    app_id = re.search(r'^appId=(\S+)\s*$', read(os.path.join(PROJ, 'gradle.properties')), re.M)
    if not app_id or not re.fullmatch(r'com\.dpsmpx\.[a-z][a-z0-9]*', app_id.group(1)):
        bad.append('gradle.properties: appId %s — нужен com.dpsmpx.<имя> строчными (Р20)'
                   % (app_id.group(1) if app_id else 'не задан'))
    for path in GRADLE_FILES:
        rel = os.path.relpath(path, PROJ)
        text = read(path)
        ids = re.findall(r'^\s*applicationId\s+(.+)$', text, re.M)
        if not ids or any("property('appId')" not in v for v in ids):
            bad.append('%s: applicationId не из appId в gradle.properties (одна точка, Р20)' % rel)
        num = lambda key: int(m.group(1)) if (m := re.search(r'^\s*%s\s+(\d+)' % key, text, re.M)) else 0
        target, compile_ = num('targetSdk'), num('compileSdk')
        if target < STORE_TARGET_SDK:
            bad.append('%s: targetSdk %d, Google Play требует %d' % (rel, target, STORE_TARGET_SDK))
        if compile_ < target:
            bad.append('%s: compileSdk %d ниже targetSdk %d' % (rel, compile_, target))
        m = re.search(r"^\s*ndkVersion\s+['\"](\d+)\.", text, re.M)
        if not m:
            bad.append('%s: ndkVersion не задан' % rel)
        elif int(m.group(1)) < NDK_16K_DEFAULT:
            bad.append('%s: NDK r%s не выравнивает .so на 16 КБ сам (нужен r%d+)'
                       % (rel, m.group(1), NDK_16K_DEFAULT))
    m = re.search(r"com\.android\.tools\.build:gradle:(\d+)\.(\d+)\.(\d+)",
                  read(os.path.join(PROJ, 'build.gradle')))
    if not m or tuple(int(x) for x in m.groups()) < AGP_16K_MIN:
        bad.append('build.gradle: AGP %s — несжатые .so выравнивает на 16 КБ только 8.5.1+'
                   % ('.'.join(m.groups()) if m else 'не найден'))
    for path in CMAKE_FILES:
        if PAGE_FLAG not in re.sub(r'#[^\n]*', '', read(path)):
            bad.append('%s: нет %s' % (os.path.relpath(path, PROJ), PAGE_FLAG))
    for path in MANIFESTS:
        text = read(path)
        for attr in ('android:appCategory="game"', 'android:enableOnBackInvokedCallback="true"'):
            if attr not in text:
                bad.append('%s: нет %s' % (os.path.relpath(path, PROJ), attr))
    java = strip_noise(read(ENGINE_ACTIVITY))
    for need in ('registerOnBackInvokedCallback', 'nativeSafeInsets', 'layoutInDisplayCutoutMode',
                 'nativeScreenRefresh'):
        if need not in java:
            bad.append('%s: нет %s' % (os.path.relpath(ENGINE_ACTIVITY, PROJ), need))
    if not loads_library_first(java):
        bad.append('%s: onCreate не вызывает System.loadLibrary до super.onCreate — '
                   'вызовы Java -> C++ (nativeSafeInsets, nativeBack) упадут '
                   'с UnsatisfiedLinkError' % os.path.relpath(ENGINE_ACTIVITY, PROJ))
    return bad


# Резервная копия игры: правила для Android 12+ (dataExtractionRules —
# облако и перенос на новый телефон) и до него (fullBackupContent).
# Только исключения: <include> сделал бы копию списком «только это», и
# сохранения с настройками выпали бы молча. Журнал — <имя>.log из
# crash::init в main.cpp (core/crashlog): одно имя на код и правила.
GAME_MANIFEST = MANIFESTS[0]
GAME_RES_XML = os.path.join(PROJ, 'app', 'src', 'main', 'res', 'xml')
BACKUP_RULES = (('dataExtractionRules', 'data-extraction-rules', ('cloud-backup', 'device-transfer')),
                ('fullBackupContent', 'full-backup-content', (None,)))
BACKUP_DROP_EXTRA = ('ladder_look',)   # снимки отладочной развёртки графики


def game_log_name():
    m = re.search(r'crash::init\(\s*"([^"]+)"', read(os.path.join(SRC, 'main.cpp')))
    return m.group(1).lower() + '.log' if m else None


def backup_problems(manifest, rules, log):
    """Расхождения правил копии: manifest — текст манифеста, rules — имя
    файла res/xml → его текст (None — файла нет), log — имя журнала."""
    if not log:
        return ['main.cpp: нет crash::init("<имя>") — не узнать имя файла журнала']
    bad = []
    if 'android:allowBackup="true"' not in manifest:
        bad.append('манифест: нет allowBackup="true" — сохранения не вернутся на новом телефоне')
    drop = {('file', name) for name in (log,) + BACKUP_DROP_EXTRA}
    for attr, root_tag, sections in BACKUP_RULES:
        m = re.search(r'android:%s="@xml/(\w+)"' % attr, manifest)
        if not m:
            bad.append('манифест: нет android:%s="@xml/…"' % attr)
            continue
        name = m.group(1) + '.xml'
        if rules.get(name) is None:
            bad.append('res/xml/%s: файла нет' % name)
            continue
        try:
            root = ET.fromstring(rules[name])
        except ET.ParseError as e:
            bad.append('res/xml/%s: не XML — %s' % (name, e))
            continue
        if root.tag != root_tag:
            bad.append('res/xml/%s: корень <%s>, нужен <%s>' % (name, root.tag, root_tag))
            continue
        for sec in sections:
            node = root if sec is None else root.find(sec)
            where = 'res/xml/%s' % name + ('' if sec is None else ' <%s>' % sec)
            if node is None:
                bad.append('%s: раздела нет' % where)
                continue
            if node.find('include') is not None:
                bad.append('%s: <include> — в копию только перечисленное, сохранения и '
                           'настройки выпадут' % where)
            have = {(e.get('domain'), (e.get('path') or '').strip('/')) for e in node.findall('exclude')}
            for dom, path in sorted(drop - have):
                bad.append('%s: %s не исключён — журнал уйдёт в копию' % (where, path))
            for dom, path in sorted(have - drop):
                bad.append('%s: исключено лишнее (%s:%s) — в копии остаются сохранения и '
                           'настройки' % (where, dom, path or '.'))
    return bad


def check_backup():
    manifest = read(GAME_MANIFEST)
    rules = {}
    for attr, _root, _sections in BACKUP_RULES:
        m = re.search(r'android:%s="@xml/(\w+)"' % attr, manifest)
        if m:
            path = os.path.join(GAME_RES_XML, m.group(1) + '.xml')
            rules[m.group(1) + '.xml'] = read(path) if os.path.exists(path) else None
    return backup_problems(manifest, rules, game_log_name())


def backup_self_test():
    """Ловит ли check_backup поломки: число пойманных из подсунутых.
    Портятся файлы, которые назвал манифест, — не первые по алфавиту в
    res/xml: другой XML там самопроверку не собьёт."""
    manifest = read(GAME_MANIFEST)
    names = {attr: re.search(r'android:%s="@xml/(\w+)"' % attr, manifest).group(1) + '.xml'
             for attr, _root, _sections in BACKUP_RULES}
    rules = {n: read(os.path.join(GAME_RES_XML, n)) for n in names.values()}
    log = game_log_name()
    full, extract = names['fullBackupContent'], names['dataExtractionRules']
    ladder = '<exclude domain="file" path="ladder_look" />'
    head, _, tail = rules[extract].partition('<device-transfer>')
    cases = [
        (manifest.replace('android:dataExtractionRules', 'android:x'), rules, log),
        (manifest.replace('android:allowBackup="true"', 'android:allowBackup="false"'), rules, log),
        (manifest, {**rules, full: rules[full].replace(log, 'other.log')}, log),
        (manifest, {**rules, full: rules[full].replace(ladder, '<include domain="file" path="saves" />')}, log),
        (manifest, {**rules, full: rules[full].replace(
            ladder, ladder + '<exclude domain="file" path="saves" />')}, log),
        (manifest, {**rules, full: None}, log),
        # Перенос на новый телефон — свой раздел: журнал там тоже не нужен.
        (manifest, {**rules, extract: head + '<device-transfer>' + tail.replace(log, 'other.log')}, log),
    ]
    return sum(1 for case in cases if backup_problems(*case)), len(cases)


# Java игры и движка: у каждого native-метода — своя функция JNI в C++.
# Без неё сборка проходит, а первый же вызов из Java (отключили геймпад,
# выбрали файл мира) — UnsatisfiedLinkError и падение игры.
JAVA_DIRS = [os.path.join(PROJ, 'app', 'src', 'main', 'java'),
             os.path.join(SRC, 'platform', 'android', 'java')]


def check_jni():
    cpp = ''
    for root, _dirs, files in os.walk(SRC):
        for name in files:
            if name.endswith('.cpp'):
                cpp += read(os.path.join(root, name))
    bad, count = [], 0
    for base in JAVA_DIRS:
        for root, _dirs, files in os.walk(base):
            for name in files:
                if not name.endswith('.java'):
                    continue
                path = os.path.join(root, name)
                java = strip_noise(read(path))
                pkg = re.search(r'^\s*package\s+([\w.]+)\s*;', java, re.M)
                prefix = 'Java_%s_%s_' % (pkg.group(1).replace('.', '_') if pkg else '', name[:-5])
                for method in re.findall(r'\bnative\s+[\w<>\[\]]+\s+(\w+)\s*\(', java):
                    count += 1
                    if not re.search(r'\b%s%s\s*\(' % (prefix, method), cpp):
                        bad.append('%s: native %s — нет %s%s в C++'
                                   % (os.path.relpath(path, PROJ), method, prefix, method))
    return bad, count


def java_body(java, head):
    """Тело метода, чей заголовок подходит под head, — до парной «}»."""
    m = re.search(head + r'[^{;]*\{', java)
    if not m:
        return None
    depth, i = 1, m.end()
    while i < len(java) and depth:
        depth += {'{': 1, '}': -1}.get(java[i], 0)
        i += 1
    return java[m.end():i - 1]


def loads_library_first(java):
    """System.loadLibrary — в onCreate до super.onCreate, прямо или через
    свой метод. NativeActivity открывает библиотеку в обход него, и ART не
    видит в ней функций Java_*: без вызова приложение падает при старте."""
    body = java_body(java, r'void\s+onCreate\s*\(')
    if body is None or 'super.onCreate' not in body:
        return False
    before = body[:body.index('super.onCreate')]
    if 'System.loadLibrary(' in before:
        return True
    for name in re.findall(r'\b(\w+)\s*\(\s*\)\s*;', before):
        inner = java_body(java, r'void\s+' + re.escape(name) + r'\s*\(\s*\)')
        if inner and 'System.loadLibrary(' in inner:
            return True
    return False


def main():
    target = min_api()
    if target == 0:
        print('  ✗ не удалось прочитать minSdk из build.gradle игры и полигона')
        return 1

    store = check_store()
    if store:
        print('  ✗ сборка не отвечает требованиям магазина:')
        for p in store:
            print('      ' + p)
        return 1

    jni, natives = check_jni()
    if jni:
        print('  ✗ native-методы Java без функции JNI (падение при первом вызове):')
        for p in jni:
            print('      ' + p)
        return 1

    backup = check_backup()
    if backup:
        print('  ✗ резервная копия игры не по решению автора (сохранения да, журнал нет; Б5):')
        for p in backup:
            print('      ' + p)
        return 1
    caught, cases = backup_self_test()
    if caught != cases:
        print('  ✗ проверка резервной копии пропускает поломки: поймано %d из %d' % (caught, cases))
        return 1

    problems, unknown, checked = check_linked_libs(target), set(), 0
    for root, _dirs, files in os.walk(SRC):
        for name in files:
            if not name.endswith(('.cpp', '.h', '.hpp')):
                continue
            path = os.path.join(root, name)
            with open(path, encoding='utf-8') as f:
                code = strip_noise(f.read())
            rel = os.path.relpath(path, PROJ)
            for line_no, line in enumerate(code.splitlines(), 1):
                for sym in FAMILY.findall(line):
                    checked += 1
                    level = API_LEVEL.get(sym)
                    if level is None:
                        unknown.add((rel, line_no, sym))
                    elif level == OBSOLETE:
                        problems.append(
                            '%s:%d: %s объявлен устаревшим и убран из свежих NDK'
                            % (rel, line_no, sym))
                    elif level > target:
                        problems.append(
                            '%s:%d: %s появился в API %d, а минимум проекта %d'
                            % (rel, line_no, sym, level, target))

    for rel, line_no, sym in sorted(unknown):
        problems.append(
            '%s:%d: %s нет в таблице уровней API '
            '(tools/hostcheck/check_android_api.py)' % (rel, line_no, sym))

    if problems:
        print('  ✗ вызовы NDK не сходятся с минимальным API %d:' % target)
        for p in problems:
            print('      ' + p)
        return 1

    # Собранный APK проверяет check_apk.py (build_gradle.sh): APK в сессии
    # собирают только по запросу автора, поэтому поломка самой проверки
    # должна всплыть здесь, раньше сборки.
    import check_apk
    apk_ok, apk_cases = check_apk.self_test()
    if not apk_ok:
        print('  ✗ проверка собранного APK (check_apk.py) пропускает поломки — см. выше')
        return 1

    print('  вызовов NDK проверено: %d, минимальный API %d — расхождений нет; '
          'targetSdk %d, страницы 16 КБ, «Назад» и вырез — по требованиям магазина; '
          'applicationId — из appId; резервная копия без журнала (самопроверка %d случаев); '
          'native-методов Java с функцией JNI: %d; '
          'System.loadLibrary — до super.onCreate; проверка APK — самопроверка %d случаев'
          % (checked, target, STORE_TARGET_SDK, cases, natives, apk_cases))
    return 0


if __name__ == '__main__':
    sys.exit(main())
