# Hardware validation

[Documentation](../README.md) / Validation

Use the [manual checks](firmware-qualification.md) to plan a run or [browse the dated records](records/)
to see what was actually tested.

## Board coverage

Match the board, image and setup in the record. The storage profile identifies the firmware, not the tests
performed: an SSH check on an SDMMC image does not establish that a card mounted. Treat checks without recorded
results as unverified. Software tests and successful builds are not hardware evidence. No target is production
qualified.

## Validation records

The [records directory](records/) is the index. Sort by filename descending for the latest test dates.
Use the [recording rules](firmware-qualification.md#record-the-run) to add a run.
