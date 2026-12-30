from cryptography.hazmat.primitives import serialization as s
from cryptography.hazmat.primitives.asymmetric import ec
from pathlib import Path
key = s.load_pem_public_key(Path('release.pub').read_bytes())
assert isinstance(key.curve,ec.SECP256R1)
point=key.public_bytes(s.Encoding.X962,s.PublicFormat.UncompressedPoint)
Path('source/trust.h').write_text('static unsigned char point[]={'+','.join(map(str,point))+'};\n')
