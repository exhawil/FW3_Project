from pathlib import Path
exec(Path(__file__).with_name('fresh.py').read_text())
main=main.replace('dir==L"framework" || dir==L"packages"','dir==L"winexe" || dir==L"sysapps" || dir==L"wowexe"')
main=main.replace('dir==L"framework"?L"Microsoft.NET/Framework64":L"System32/DriverStore/FileRepository"','dir==L"winexe"?L"WinSxS":dir==L"wowexe"?L"SysWOW64":L"SystemApps"')
main=main.replace('dir==L"framework"?L".dll":L".sys"','dir==L"sysapps"?L".dll":L".exe"')
(dst/'newsets.cpp').write_text(main)
