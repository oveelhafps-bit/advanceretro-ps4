"""param.sfo do Teste do PS4: python3 sfo.py <arquivo>"""
import struct
import sys

CAMPOS = {'APP_TYPE': 1, 'APP_VER': ('01.00', 8), 'ATTRIBUTE': 0, 'CATEGORY': ('gd', 4), 'CONTENT_ID': ('IV0000-ADVR00001_00-TESTEDOPS4000000', 48),
          'SYSTEM_VER': 0x04508000, 'TITLE': ('Teste do PS4', 128), 'TITLE_ID': ('ADVR00001', 12), 'VERSION': ('01.00', 8)}
indice = nomes = dados = b''
for k, v in sorted(CAMPOS.items()):
    b = struct.pack('<I', v) if isinstance(v, int) else v[0].encode() + b'\0'
    total = 4 if isinstance(v, int) else v[1]
    indice += struct.pack('<HHIII', len(nomes), 0x0404 if isinstance(v, int) else 0x0204, len(b), total, len(dados))
    nomes += k.encode() + b'\0'
    dados += b.ljust(total, b'\0')
nomes += b'\0' * (-len(nomes) % 4)
ini = 20 + len(indice)
with open(sys.argv[1], 'wb') as f:
    f.write(struct.pack('<4sIIII', b'\0PSF', 0x101, ini, ini + len(nomes), len(CAMPOS)) + indice + nomes + dados)
