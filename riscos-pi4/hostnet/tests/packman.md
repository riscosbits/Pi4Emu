# PackMan list update regression

On the Windows 0.1.0 kit, a first list update in PackMan 0.9.7-1 could fail with “Recv failure: Unknown error 228”. The socket had returned data. The host could not translate the first address of the 16 KiB Socket_Recv buffer. In the original module HN_RC_BADADDR becomes error &1E4, whose low byte is 228.

HostNet 6.01 uses the guest CPU to read one byte per page before the host consumes the data. It checks the application memory limit and OS_ValidateAddress first. The helper applies to Socket_Recv buffers up to 64 KiB. Other socket calls retain their existing behaviour.

## Reproduce with a disposable SD

1. Use the stock 5.31 Studio profile with HostNet enabled, an empty share and a fresh copy of the clean overlay. Direct HOSTNET_TRACE and VMCH_TRACE to private local logs for this check.
2. Start PackMan on the desktop. Accept the first offer to update lists. On later boots choose **Update lists** from the icon bar menu. Leave all packages unselected.
3. Verify that the dialogue reaches **Done**. Check the modification times and sizes with `*Info <Packages$Dir>.Lists.*`. Confirm the socket trace shows positive Recv counts without rc=3. There should be no corresponding translation failure in the VMChannel log.
4. Repeat with the optional autobuilt feed in Choices:PackMan.Sources. All four lists should refresh, including the redirected programs-armv5 feed.

The clean three-source test failed on 6.00 at &00534DD8. The same address succeeded on 6.01. A separate boot with four sources also reached Done. These tests check the list transfer only.

## Apply to the Windows 0.1.0 module

The full module build uses build-hostnet.sh. For installations with the exact original 6.00 module, the following command assembles the same page preparation code and inserts it before the existing SWI dispatcher. It validates both input and output hashes and refuses to overwrite an existing destination.

```text
python upgrade-hostnet.py "original/HostNet,ffa" "updated/HostNet,ffa" --llvm "path/to/llvm/bin"
```

Use the supplied output file as a RISC OS module (filetype FFA). The standalone update retains the date of the base module and reports version 6.01.
