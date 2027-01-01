from pathlib import Path
exec(Path(__file__).with_name('fresh.py').read_text())
main=main.replace('dir==L"framework" || dir==L"packages"','dir==L"framework" || dir==L"packages" || dir==L"native" || dir==L"resources" || dir==L"clr32"')
main=main.replace('dir==L"framework"?L"Microsoft.NET/Framework64":L"System32/DriverStore/FileRepository"','dir==L"framework"?L"Microsoft.NET/Framework64":dir==L"packages"?L"System32/DriverStore/FileRepository":dir==L"resources"?L"SystemResources":dir==L"clr32"?L"Microsoft.NET/Framework":L"assembly"')
main=main.replace('dir==L"framework"?L".dll":L".sys"','dir==L"packages"?L".sys":dir==L"resources"?L".mun":L".dll"')
(dst/'cross.cpp').write_text(main)
