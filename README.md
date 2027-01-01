# Filesystem-UDF

## Offline engineering handbook

The [UDF handbook](docs/UDF.pdf) explores **Descriptor sequences and partition maps**. Its 38 pages include a worked image, annotated source, field tables, I/O traces, recovery exercises and a linked index.

The lab pins the provider source at [f92c30230e3e](https://github.com/Infiltrator-Projects/Filesystem-UDF/tree/f92c30230e3e7a6420d9572551b28adb0baa96d1). It exercises the stated geometry. The project’s qualification limits still apply.

Save the original PDF and extract the attached `workshop.zip`. With the Linux development tools listed in the lab, run these commands from the checkout root using a fresh study directory.

```sh
mkdir study
pdfdetach -save 1 -o study/workshop.zip docs/UDF.pdf
cd study
unzip -q workshop.zip
sh run.sh
python3 construct.py empty
python3 construct.py example
cmp example.img specimen.img
```

The Python constructors use the recorded sector placements for this example. The separate compiled exercise calculates the layout through the formatter. Both work on new regular files without network access. See `START.txt` and `ORIGIN` in the attachment for prerequisites and source revisions.

## Mandatory original operating-system compatibility

**Modern implementation; original filesystem behaviour; complete native compatibility.** This is a binding engineering requirement for this provider, not a claim that qualification is already complete.

- The authoritative target is the original on-disk format and the original operating system(s) for each supported historical version and variant. Use original specifications, manuals, reference implementations and observed original-system behaviour; a modern driver or utility is an independent oracle, not a substitute for the original system.
- Media created or modified by the Common V2 provider must be recognised and usable by the original system, and original-system media must be usable by the provider. Verify bidirectional creation, reading, writing, modification, remounting and native checking/repair wherever applicable. For non-file formats, apply the equivalent native lifecycle and semantics.
- Preserve native signatures, structures, allocation rules, metadata, names, limits, feature flags, ordering, recovery semantics and variant boundaries. Implement every applicable original feature; do not invent unsupported features or silently substitute another format. Default to the original-compatible profile; later legitimate native variants must be explicitly selected where necessary.
- Better algorithms, caching, memory management, indexing, allocation and defragmentation are encouraged only when their externally observable behaviour and resulting media remain fully compatible. No private on-disk journals, reserved-field markers, proprietary extensions or modernised format semantics. Do not consume reserved space contrary to original rules.
- The production implementation remains the canonical Common V2 shared object; no kernel VFS/FUSE, external formatter or alternate production engine may substitute for it. External implementations may be used as independent test oracles only.
- Qualification must include original-system interoperability on genuine hardware or an authentic original OS running in emulation/virtualisation, including both media origins, native limits and variants, and applicable native recovery/maintenance. Record OS/version, geometry, exact source revision, operations, evidence and limitations. Modern-tool exchange, internal tests, packaging, and publication are separate evidence; none alone establishes original-system parity. Never weaken tests or report unsupported operations as successful.
- Treat any discovered incompatibility as a defect, even after a stable release. Keep implementation completion, original-system interoperability and release status distinct; explicitly record unverified scope and do not claim full compatibility before it is demonstrated.


[v0.1.0 runtime release](https://github.com/Infiltrator-Projects/Filesystem-UDF/releases/tag/v0.1.0) is published with the amd64 DEB and native RUN. Published release scope is distinct from subsequent main-branch changes and further qualification.

## 1. Purpose and format scope

Universal Disk Format (UDF), based on ECMA-167. This repository is the designated independent implementation home for InfiltratorOS. The standalone module supports reading existing UDF media and a bounded UDF 1.02 overwritable profile.

## 2. On-disk architecture and invariants

Volume descriptors, partition maps, file entries, allocation descriptors and directory records establish logical-to-physical mapping. VAT and metadata partitions are revision-specific; do not interpret one mapping mode as another. The qualified development profile is narrower than the complete format.

## 3. Common V2 implementation and capabilities

The single self-contained `UDF.so` exposes `infiltrator_filesystem_api_v2` to Boot and hosted consumers. The reader supports a single physical partition, CS0 Unicode names, file entries and extended file entries, inline, short and long allocation descriptors, continuation extents, sparse data and symbolic links.

The writable profile requires an exclusive, durable, offline host. Formatting uses 2048-byte blocks on 512-byte logical sectors and 4096-byte blocks on 4Kn drives. Mounts preserve the recorded block size when media moves between devices. Aligned read-modify-write supports existing 2048-byte volumes on 4Kn hosts. The profile covers 8 MiB to 16 GiB volumes with an overwritable physical partition beginning at block 257, a space bitmap, one root directory block and ordinary file entries with short allocation descriptors. New names are printable ASCII. Regular files must be smaller than 1 GiB. Create, rename, truncate, delete, file growth, overwrite, extent paging, whole-volume allocation paging, integrity checks, single-file and volume relocation and optional 10% free gaps are implemented. Unsupported layouts are refused for mutation. This release does not implement directory creation, VAT, sparable partitions or metadata partitions.

## 4. Integrity, mutation, allocation and recovery

An exclusive mount checks the anchors, descriptor sequences, root, file entries and bitmap. Writes copy changed blocks to disjoint storage. A standard open logical volume integrity descriptor marks the interval in which the published file entry and the allocation bitmap can differ. Explicit recovery walks the authoritative file entries, refuses overlapping or ambiguous ownership, rebuilds the bitmap and closes the integrity descriptor. A read-only host refuses an open volume. No private transaction records are used.

## 5. Build, installation and release

Use the Libraries revision pinned in CI. Run `make` and `make check MEDIA=/path/to/media.img PROOF=/path/to/proof.bin` with the genisoimage fixture generated by the workflow. The native package installs `/System/Libraries/Filesystems/UDF.so` and `/System/Resources/Manuals/Filesystems/UDF.pdf`.

## 6. Qualification and limitations

The test suite includes read-only media from genisoimage, unaligned rewrites, five flush failures per policy on both host sector sizes, repeated recovery and corruption refusal. The writable test also accepts an empty 128 MiB image created with `mkudffs --blocksize=2048 --media-type=hd --udfrev=1.02 --label=LD_UDF --ad=short`. Only a memory copy is mutated. These tests do not establish original operating-system, physical power-loss or optical-drive interoperability.

## 7. Technical references and provenance

- [Technical reference (PDF)](docs/UDF.pdf) — original-format technical reference as one integrated manual and [PDF stream source](docs/UDF.pdfstreams); not an operational manual.

- [Pinned central source baseline](https://github.com/Infiltrator-Projects/Filesystems/tree/101026021d9088d80b7f0f472d9061f0e2c688a3/native/filesystems/udf)
- [Native design](native/filesystems/udf/DESIGN.md)
- [Migration and qualification plan](MIGRATION_STATUS.md)
- [Earlier compact edition drawing source](docs/UDF.pdfstreams) and [PDF](docs/UDF.pdf)
- [Project philosophy](docs/PHILOSOPHY.md)
- [Common ABI](https://github.com/Infiltrator-Projects/Libraries)

Preserve inherited notices and licences on source extraction; new project-authored code uses GPL-3.0-or-later. The [technical reference](docs/UDF-TECHNICAL-REFERENCE.md) expands original-format research. The PDF preserves both older documents as historical appendices; published runtime and additional qualification are recorded separately. Central code or test results are not evidence of an independent provider.
