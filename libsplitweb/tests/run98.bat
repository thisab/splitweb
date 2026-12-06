@echo off
rem libsplitweb 2.5a test run for Windows 98. Copy this file and SW_TEST.EXE
rem into a local directory (for example C:\SPLITWEB), not a network drive,
rem and run RUN.BAT from an MS-DOS Prompt in that directory.
if not exist SW_TEST.EXE goto missing
echo libsplitweb 2.5a run > INFO.TXT
ver >> INFO.TXT
echo Start: >> INFO.TXT
echo.| date >> INFO.TXT
echo.| time >> INFO.TXT
SW_TEST.EXE -o OUT.TXT -e ERR.TXT
if errorlevel 255 goto e255
if errorlevel 3 goto eother
if errorlevel 2 goto e2
if errorlevel 1 goto e1
echo Exit code: 0 (all tests passed) >> INFO.TXT
goto done
:e1
echo Exit code: 1 (some tests failed) >> INFO.TXT
goto done
:e2
echo Exit code: 2 (bad arguments or output file not writable) >> INFO.TXT
goto done
:e255
echo Exit code: 255 or more (abnormal termination) >> INFO.TXT
goto done
:eother
echo Exit code: between 3 and 254 (unexpected) >> INFO.TXT
:done
echo End: >> INFO.TXT
echo.| time >> INFO.TXT
echo Finished. Results: INFO.TXT, OUT.TXT, ERR.TXT
goto end
:missing
echo SW_TEST.EXE not found in the current directory.
:end
