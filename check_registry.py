from pathlib import Path
import xml.etree.ElementTree as ET,subprocess
root=ET.parse('build/xr.xml')
types={int(e.get('value')):e.get('name') for e in root.findall(".//enums[@name='XrActionType']/enum") if e.get('value')}
n=0
for line in subprocess.check_output(['build/test_universal.exe','--dump'],text=True).splitlines():
 if not line.startswith('BIND '):continue
 _,profile,full,t=line.split()
 obj=root.find(".//interaction_profile[@name='/interaction_profiles/"+profile+"']")
 hand='/'.join(full.split('/')[:4])
 assert any(c.get('subpath')==full[len(hand):] and c.get('user_path',hand)==hand and c.get('type')==types[int(t)] for c in obj.findall('component')),line
 n+=1
assert n==69,n
print('PASS Khronos registry paths, hands and action types',n)
