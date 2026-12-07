@echo off
rem Mattekar one-shot product setup (ADR 0009). Zero logic, just finds
rem Python and forwards to the real orchestrator. All setup logic lives in Python.
rem
rem   setup.bat                 build the whole project + register the nightly
rem   setup.bat --with-re       + frida + Ghidra/cvdump/x64dbg + portable JDK
rem   setup.bat --skip-engine   iterate without the (long) engine build
rem   setup.bat --nvidia-zip Z  install NVIDIA DLSS/Streamline from YOUR download (ADR 0042)
rem   setup.bat --check         report prerequisites, incl. what to download for NVIDIA
py "%~dp0tools\bootstrap.py" %*
