# finalmouse-battery-reporter

Reports Finalmouse battery level via HID and writes either a JSON payload or a Waybar/Vibar-compatible text payload to a cache file.

## Dependencies

- `gcc`
- `hidapi` (`libhidapi-hidraw`)
- `systemd --user`

## Build

```bash
nix build
./result/bin/finalmouse_battery_reporter
```

Or with the existing script:

```bash
./scripts/build.sh
```

Build output:

- `./build/finalmouse_battery_reporter`

## Install (recommended)

```bash
./scripts/install.sh
```

This will:

- build the binary
- install it to `~/.local/bin/finalmouse_battery_reporter`
- install and enable `~/.config/systemd/user/finalmouse-battery-reporter.service`
- start the service immediately

Default output file written by the service:

- `~/.cache/finalmouse/battery`

The file contains the latest valid reading. The reporter requests one on connection
and every 60 seconds. It removes the cache at startup, on disconnect or shutdown,
when the receiver reports an unknown voltage, and after three consecutive polls
without a valid reading. The next valid report recreates the file in the selected
format.

## Service management

```bash
systemctl --user status finalmouse-battery-reporter.service
journalctl --user -u finalmouse-battery-reporter.service -f
systemctl --user restart finalmouse-battery-reporter.service
```

## Uninstall

```bash
./scripts/uninstall.sh
```

## Configuration

Runtime environment variables:

- `FMBR_OUTPUT_FILE`: override battery output file path.
- `FMBR_OUTPUT_FORMAT`: output format, one of `json` (default), `text`, or `raw`.
- `FMBR_ICON_FORMAT`: icon representation for JSON output, either `name` (default) or `unicode`.
- `FMBR_COLOR_FORMAT`: color representation for JSON output, either `hex` (default) or `name`.

By default, the output file contains:

```json
{"text":"42%","color":"#ffd60a","icon":"battery-2"}
```

When `FMBR_ICON_FORMAT=unicode`, JSON output uses battery glyphs instead:

```json
{"text":"42%","color":"#ffd60a","icon":""}
```

Available icon names are `battery`, `battery-1`, `battery-2`, `battery-3`, and `battery-4`.

When `FMBR_COLOR_FORMAT=name`, JSON output uses semantic color names instead of hex colors:

```json
{"text":"42%","color":"none","icon":"battery-2"}
```

Available color names are `error`, `secondary`, and `none`.

When `FMBR_OUTPUT_FORMAT=raw`, the output file contains only the numeric percentage:

```text
42
```

## Nix development

```bash
nix develop
```

This provides the compiler and `hidapi` development inputs needed for local builds.

## NixOS module

This flake also exports `nixosModules.default`, so a host can consume the package and
user service directly from the app repo.

Example:

```nix
{
  imports = [
    inputs.finalmouse-battery-reporter.nixosModules.default
  ];

  services.finalmouseBatteryReporter = {
    enable = true;
    outputFile = "%h/.cache/finalmouse/battery";
    outputFormat = "json";
    iconFormat = "name";
    colorFormat = "hex";
  };
}
```

Available NixOS module options:

- `services.finalmouseBatteryReporter.enable`
- `services.finalmouseBatteryReporter.package`
- `services.finalmouseBatteryReporter.outputFile`
- `services.finalmouseBatteryReporter.outputFormat`
- `services.finalmouseBatteryReporter.iconFormat`
- `services.finalmouseBatteryReporter.colorFormat`
