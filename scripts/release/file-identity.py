"""usage: file-identity.py DIRECTORY_WITH_PEFILE FILE.exe... : icons, name, version, publisher and rights of each file."""
import sys; sys.path.insert(0,sys.argv[1])
import pefile
for f in sys.argv[2:]:
    pe=pefile.PE(f,fast_load=True); pe.parse_data_directories([2])
    types={e.struct.Id:e for e in pe.DIRECTORY_ENTRY_RESOURCE.entries}
    info={}
    for fi in getattr(pe,'FileInfo',[]):
        for e in fi:
            for st in getattr(e,'StringTable',[]): info.update({k.decode():v.decode('utf-8','replace').strip() for k,v in st.entries.items()})
    print(f.split('/')[-1], 'icons', len(types[3].directory.entries) if 3 in types else 0, {k:info.get(k) for k in('ProductName','FileDescription','FileVersion','ProductVersion','CompanyName','LegalCopyright')})
