from pathlib import Path
from wordfreq import top_n_list
from spylls.hunspell import Dictionary
import sys,tarfile,re
sys.path.insert(0,'tools/content')
from build_packages import normalized
root=Path('tools/content/dictionaries')
with tarfile.open('build/scowl.tar.gz') as t:
 words=set(); basic=set()
 for m in t.getmembers():
  if not re.search(r'/final/(english|american)-(words|contractions)\.(10|20|35|40|50|60|70)$',m.name):continue
  for raw in t.extractfile(m).read().decode('latin1').splitlines():
   if raw[:1].isupper():continue
   w=normalized(raw)
   if w:
    words.add(w)
    if m.name.endswith(('.10','.20','.35')):basic.add(w)
 selected=set(basic)
 for w in top_n_list('en',1000000):
  if len(selected)>=100000:break
  if w in words:selected.add(w)
 for w in sorted(words):
  if len(selected)>=100000:break
  selected.add(w)
 print('en',len(selected),'basic included',len(basic),flush=True)
 assert len(selected)==100000
 (root/'en.txt').write_text('\n'.join(sorted(selected))+'\n',encoding='utf8')
d=Dictionary.from_files(str(root/'es_ES'));seen=set();words=[]
for item in top_n_list('es',1000000):
 w=normalized(item)
 if w and w not in seen and d.lookup(w):
  seen.add(w); words.append(w)
  if len(words)==50000:break
assert len(words)==50000
print('es',len(words),flush=True)
(root/'es.txt').write_text('\n'.join(words)+'\n',encoding='utf8')
