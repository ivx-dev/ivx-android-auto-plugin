#!/usr/bin/env python3
# Takes the head-unit credential that upstream compiles in out of a checkout of the engine, before any patch of ours
# is applied (IVX-PRJ-001 §0: no key of anybody in anything of ours). A diff that removed it would carry it, so it is cut here.
#   strip-credential.py ENGINE_CHECKOUT
# Exit 0: cut, and no PEM marker of a private key or a certificate is left in src/ or include/. 1: something is left.
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
cryptor = root / "src/Common/Cryptor.cpp"
text = cryptor.read_text()
# Each constant is `const std::string Cryptor::cNAME = "...\n\` lines up to the line that ends with `";`.
pattern = re.compile(r'^\s*const std::string Cryptor::c(Certificate|PrivateKey) = ".*?";\n', re.S | re.M)
text, cut = pattern.subn("", text)
cryptor.write_text(text)
header = root / "include/Common/Cryptor.hpp"
h = header.read_text()
h, cut_h = re.subn(r'^\s*const static std::string c(Certificate|PrivateKey);\n', "", h, flags=re.M)
header.write_text(h)
markers = re.compile(rb"-----BEGIN [A-Z ]*(PRIVATE KEY|CERTIFICATE)-----")
left = [str(p.relative_to(root)) for d in ("src", "include") for p in (root / d).rglob("*") if p.is_file() and markers.search(p.read_bytes())]
print(f"cut {cut} constant(s) and {cut_h} declaration(s); left with a PEM marker: {left or 'none'}")
sys.exit(1 if left or cut != 2 or cut_h != 2 else 0)
