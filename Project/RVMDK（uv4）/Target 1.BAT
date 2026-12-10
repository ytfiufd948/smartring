SET PATH=D:\ARM\ARMCC\Bin;C:\Windows\system32;C:\Windows;C:\Windows\System32\Wbem;C:\Windows\System32\WindowsPowerShell\v1.0\;C:\Windows\System32\OpenSSH\;C:\Program Files (x86)\NVIDIA Corporation\PhysX\Common;C:\Program Files\NVIDIA Corporation\NVIDIA NvDLISR;C:\Program Files\dotnet\;D:\www\Git\cmd;C:\Users\ÍõÌí²Ê\AppData\Local\Microsoft\WindowsApps;D:\Microsoft VS Code\bin;D:\Microsoft VS Code\bin\copilot-shim
SET ARMCC5_ASMOPT=--diag_suppress=9931
SET ARMCC5_CCOPT=--diag_suppress=9931
SET ARMCC5_LINKOPT=--diag_suppress=9931
SET CPU_TYPE=STM32F103C8
SET CPU_VENDOR=STMicroelectronics
SET UV2_TARGET=Target 1
SET CPU_CLOCK=0x00B71B00
"D:\ARM\ARMCC\Bin\ArmCC" --Via ".\objects\main.__i"
"D:\ARM\ARMCC\Bin\ArmCC" --Via ".\objects\stm32f10x_gpio.__i"
"D:\ARM\ARMCC\Bin\ArmCC" --Via ".\objects\stm32f10x_rcc.__i"
"D:\ARM\ARMCC\Bin\ArmAsm" --Via ".\objects\startup_stm32f10x_md._ia"
"D:\ARM\ARMCC\Bin\ArmCC" --Via ".\objects\system_stm32f10x.__i"
"D:\ARM\ARMCC\Bin\ArmLink" --Via ".\Objects\Led_test.lnp"
"D:\ARM\ARMCC\Bin\fromelf.exe" ".\Objects\Led_test.axf" --i32combined --output ".\Objects\Led_test.hex"
