LUMEN OS  --  NT-style architecture, prism 0.3

  C:\Windows\System32\ntoskrnl.exe   kernel executive (memory, processes, I/O, syscalls)
  C:\Windows\System32\hal.dll        hardware abstraction layer (PIC, PIT, RTC, serial, ports)
  C:\Windows\System32\bootvid.dll    boot video / console
  C:\Windows\System32\drivers\i8042prt.sys   PS/2 keyboard + mouse driver

Try:  dir   cd Windows\System32   systeminfo   explorer   hello crash   plasma   help
  ntfstest   run the NTFS/storage regression executable (reports unsupported tests as SKIP)

ntapitest     run the native x64/WOW64 NT I/O API regression executable (ntapitest32 for WOW64)

k32filetest   test Win32 kernel32 file APIs through the native NT I/O service (x64)
k32filetest32 test the same Win32 file APIs through WOW64 (x86), including persistent NTFS create/grow/rename/delete
