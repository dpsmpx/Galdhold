#!/usr/bin/env python3
"""Ищет секреты в файлах репозитория.

Репозиторий закрыт (docs/direction/DECISIONS.md, Р12), а поиска
секретов GitHub в закрытом репозитории личного аккаунта нет — его
заменяет эта проверка. Ловит токены и ключи распространённых служб,
закрытые ключи и файлы, которым в репозитории не место (хранилища
ключей подписи, .env). Пароли релизной подписи берутся только из
окружения (app/build.gradle) — в файлах их быть не должно.

Проверяются файлы, которые отслеживает Git (без third_party/). Если
Git недоступен — все файлы, кроме каталогов сборки.
"""
import os
import re
import subprocess
import sys

PROJ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

PATTERNS = [
    ('токен GitHub', re.compile(r'\bgh[pousr]_[A-Za-z0-9]{36,}\b')),
    ('токен GitHub', re.compile(r'\bgithub_pat_[A-Za-z0-9_]{60,}\b')),
    ('ключ AWS', re.compile(r'\bAKIA[0-9A-Z]{16}\b')),
    ('ключ Google API', re.compile(r'\bAIza[0-9A-Za-z_\-]{35}\b')),
    ('токен Slack', re.compile(r'\bxox[abprs]-[0-9A-Za-z\-]{10,}\b')),
    ('ключ Anthropic или OpenAI', re.compile(r'\bsk-(?:ant-)?[A-Za-z0-9_\-]{32,}\b')),
    ('закрытый ключ', re.compile(r'-----BEGIN (?:RSA |EC |DSA |OPENSSH |PGP |ENCRYPTED )?PRIVATE KEY-----')),
]

# Файлы, которым в репозитории не место, — по имени. Сертификаты
# (.pem, .crt) — открытые: закрытый ключ в них ловит шаблон выше.
FORBIDDEN = re.compile(r'(\.keystore|\.jks|\.p12|\.pfx|\.key|(^|/)\.env|(^|/)\.git-credentials'
                       r'|(^|/)google-services\.json|(^|/)local\.properties)$')

SKIP_DIRS = ('third_party/', 'build/', '.git/', '.gradle/', 'app/build/', '.cxx/')


def files():
    try:
        out = subprocess.run(['git', '-C', PROJ, 'ls-files', '-z'], capture_output=True, check=True)
        return [f for f in out.stdout.decode('utf-8', 'replace').split('\0') if f]
    except (OSError, subprocess.CalledProcessError):
        found = []
        for root, dirs, names in os.walk(PROJ):
            rel_root = os.path.relpath(root, PROJ)
            dirs[:] = [d for d in dirs if not (os.path.join(rel_root, d) + '/').lstrip('./').startswith(SKIP_DIRS)]
            for n in names:
                found.append(os.path.normpath(os.path.join(rel_root, n)))
        return found


def main():
    errors = []
    for rel in files():
        if rel.startswith(SKIP_DIRS):
            continue
        if FORBIDDEN.search(rel):
            errors.append(f'{rel}: такому файлу не место в репозитории')
            continue
        path = os.path.join(PROJ, rel)
        try:
            with open(path, 'rb') as f:
                data = f.read(4 * 1024 * 1024)
        except OSError:
            continue
        if b'\0' in data[:8192]:
            continue  # двоичный файл
        text = data.decode('utf-8', 'replace')
        for what, rx in PATTERNS:
            m = rx.search(text)
            if m:
                line = text.count('\n', 0, m.start()) + 1
                errors.append(f'{rel}:{line}: похоже на {what}')
    if errors:
        print('✗ В репозитории найдены секреты или файлы ключей:')
        for e in errors:
            print('    ' + e)
        print('  Убрать из файла и из истории, ключ — отозвать и выпустить заново.')
        return 1
    print('✓ секретов и файлов ключей в репозитории нет')
    return 0


if __name__ == '__main__':
    sys.exit(main())
