from pathlib import Path
from PIL import Image
import numpy as np,json
w=Path("Fam3D/work/four")
import collections
names=['bodyor','clothes','eye','hair','longhair','weiba']
def load(name):
 obj=np.load(w/(name+'.npz'));m=obj['world']
 p=obj['pos']@m[:3,:3].T+m[:3,3]
 f=obj['ids'][obj['tri']]
 labels=np.arange(len(p))
 for a,b,c in f:
  k=labels[a]
  for j in (b,c):
   if labels[j]!=k:labels[labels==labels[j]]=k
 ids=collections.Counter(labels).most_common()
 ix={k:i for i,(k,l) in enumerate(ids)}
 cid=np.array([ix[k] for k in labels])
 return obj,p,f,cid
