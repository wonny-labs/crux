# SSH scenario of the framework

This scenario runs the framework with SSH and SFTP on `native_sim`, on the Wolf profile. `run_ssh.py` drives the image with the host's OpenSSH client. No CI job runs it. Run it by hand on Linux.

## West groups

The workspace needs two west groups that are off by default (`west.yml`):

- `crux-secure-management`: wolfSSL, wolfSSH and wolfPSA.
- `crux-framework-test`: picolibc, which the framework's `native_sim` scenarios use.

```sh
west config manifest.group-filter -- +crux-secure-management,+crux-framework-test
west update
```

## Build and run

```sh
west build -p always -b native_sim/native/64 -d build/framework-ssh crux/tests/framework/ssh \
  -- -DEXTRA_CONF_FILE=wolf.conf
python3 crux/tests/framework/ssh/run_ssh.py build/framework-ssh
```

The driver checks the start order and the host key fingerprint, logs in with a password and runs `help`, checks that SSH has no `test fault` command, puts, lists and gets a file over SFTP, and downloads the log file of the start from the read-only area `logs`. The log file is written 30 seconds after the start, so the driver waits for it. Exit status 0 means every check passed.
