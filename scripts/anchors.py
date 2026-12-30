print("#include <bearssl.h>")
"""Export only public names and verification keys from selected system roots."""
from pathlib import Path
from cryptography import x509
from cryptography.hazmat.primitives.asymmetric import rsa,ec
from cryptography.hazmat.primitives import serialization as s
def array(b):
    return '{(unsigned char[]){'+','.join(map(str,b))+'},'+str(len(b))+'}'
def num(n):
    return array(n.to_bytes((n.bit_length()+7)//8,'big'))[1:-1]
print('static const br_x509_trust_anchor roots[]={')
for path in sorted(Path('/etc/ssl/certs').glob('*.pem')):
    if not path.name.startswith(('DigiCert_Global','DigiCert_TLS','USERTrust_','Sectigo_Public_','ISRG_Root','GTS_Root','Microsoft_RSA_')):continue
    c=x509.load_pem_x509_certificate(path.read_bytes())
    k=c.public_key()
    print('/*',path.stem,'*/')
    print('{'+array(c.subject.public_bytes())+',BR_X509_TA_CA,',end='')
    if isinstance(k,rsa.RSAPublicKey):
        p=k.public_numbers()
        print('{BR_KEYTYPE_RSA,{.rsa={'+num(p.n)+','+num(p.e)+'}}}},')
    else:
        print('{BR_KEYTYPE_EC,{.ec={BR_EC_'+k.curve.name+','+array(k.public_bytes(s.Encoding.X962,s.PublicFormat.UncompressedPoint))[1:-1]+'}}}},')
print('};')
