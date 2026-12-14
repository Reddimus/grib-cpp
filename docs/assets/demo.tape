Output docs/assets/demo.gif

Set Shell "bash"
Set FontSize 16
Set Width 920
Set Height 380
Set Padding 20
Set Theme "Catppuccin Mocha"
Set Framerate 24
Set TypingSpeed 40ms

Hide
Type "export PS1='$ '"
Enter
Type "clear"
Enter
Show

Sleep 400ms
Type "# Pull one 2 m temperature field (~860 KB) out of a >400 MB NOAA GFS GRIB2 file"
Enter
Sleep 400ms
Type "./build/examples/example_nomads_idx"
Enter
Sleep 3.5s

Type "# Pull one 2t record (~310 KB) from ECMWF Open Data via its NDJSON .index"
Enter
Sleep 400ms
Type "./build/examples/example_ecmwf_index"
Enter
Sleep 3.5s
