@echo off
rem SPDX-License-Identifier: MIT
rem Starts partitions.ps1 beside it, as administrator.
powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File \"%~dp0partitions.ps1\"'"
