# Contributing

Bug reports, fixes and new ideas are welcome. The [roadmap](README.md#roadmap) is a good place to find something to work on.

1. Fork the repository and create a branch.
2. Follow the [setup steps](README.md#setup) to create your own `src/secrets.h`.
3. Make your change and check that it builds with `pio run` or the PlatformIO **Build** button.
4. Test on real hardware if you can. In the pull request, say what you tested and on which board and displays.
5. If you change wiring, pins or behaviour, update the README too.

To compile without a Spotify account, copy `src/secrets.example.h` to `src/secrets.h` and leave the placeholder values.

## Keep secrets out

- Never commit `src/secrets.h` or put real values in `src/secrets.example.h`.
- Do not share compiled firmware (`.bin`, `.elf`). Your Wi-Fi password and Spotify credentials are inside it.
- Remove your network name, IP address and tokens from serial logs and photos before posting them in an issue.
