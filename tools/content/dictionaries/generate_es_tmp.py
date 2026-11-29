from pathlib import Path
from wordfreq import top_n_list
from spylls.hunspell import Dictionary
import sys
sys.path.insert(0,'tools/content')
from build_packages import normalized
root=Path('tools/content/dictionaries')
for lang,base,target in [('es','es_ES',50000)]:
 d=Dictionary.from_files(str(root/base)); seen=set(); words=[]
 for item in top_n_list(lang,1000000):
  w=normalized(item)
  if w and w not in seen and d.lookup(w):
   seen.add(w); words.append(w)
   if len(words)==target: break
 print(lang,len(words),flush=True)
 if len(words)!=target: raise ValueError('Not enough words')
 (root/(lang+'.txt')).write_text('\n'.join(words)+'\n',encoding='utf8')

