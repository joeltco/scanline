from cryptography.hazmat.primitives import hashes,serialization
from cryptography.hazmat.primitives.asymmetric import ec,utils
from pathlib import Path
import hashlib,struct,re,sys

def manifest(key,payload,version,note):
    assert 256<=len(payload)<=3*1024*1024 and len(note)<=47 and note.isprintable()
    data=struct.pack('>8sII32s48s',b'SCAN240A',version,len(payload),hashlib.sha256(payload).digest(),note.encode('ascii').ljust(47))
    sig=key.sign(data,ec.ECDSA(hashes.SHA256()))
    return data+b''.join(x.to_bytes(32,'big') for x in utils.decode_dss_signature(sig))

if __name__=='__main__':
    keyfile=Path(sys.argv[1]).resolve()
    if keyfile.is_relative_to(Path.cwd()) or keyfile.stat().st_mode&0o077:sys.exit('Use a protected external signing file')
    key=serialization.load_pem_private_key(keyfile.read_bytes(),None)
    assert key.public_key().public_numbers()==serialization.load_pem_public_key(Path('release.pub').read_bytes()).public_numbers()
    h=Path('source/update.h').read_text()
    v=int(re.search(r'#define BUILD_ID (\d+)',h)[1])
    assert f'"{v//10000}.{v//100%100}.{v%100}"' in h
    payload=Path('scanline.dol').read_bytes()
    Path('dist').mkdir(exist_ok=True)
    Path('dist/scanline.sig').write_bytes(manifest(key,payload,v,'Arcade 224-in-240 CRT overscan fix + MAME2003+'))
    Path('dist/scanline.dol').write_bytes(payload)
