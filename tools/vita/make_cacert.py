#!/usr/bin/env python3
"""Mozilla's certificate authorities in one file, for the Vita's updates (frontend/achievements_http.cpp).

    make_cacert.py OUTPUT

From the ca-certificates package's own files (Debian and Ubuntu), never from /etc/ssl: that list may also have
authorities added on this computer (a company's proxy), which must not go to players.
"""
import sys
from pathlib import Path

SOURCE = Path('/usr/share/ca-certificates/mozilla')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    certificates = [p.read_text(encoding='ascii').strip() for p in sorted(SOURCE.glob('*.crt'))]
    certificates = [c for c in certificates if c.startswith('-----BEGIN CERTIFICATE-----')]
    if len(certificates) < 50:
        sys.exit(f'No certificate authorities in {SOURCE}: install the ca-certificates package')
    Path(sys.argv[1]).write_text('\n'.join(certificates) + '\n', encoding='ascii')


if __name__ == '__main__':
    main()
