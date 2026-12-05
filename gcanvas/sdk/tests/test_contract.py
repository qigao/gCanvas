import unittest

from gcanvas.sdk import contract


FREETYPE = next(port for port in contract.manifest()["overrides"] if port["name"] == "freetype")


def status(triplet, **changes):
    fields = {
        "Package": "freetype",
        "Architecture": triplet,
        "Version": FREETYPE["version"],
        "Status": "install ok installed",
        "Abi": "test-abi",
    }
    if FREETYPE["port-version"]:
        fields["Port-Version"] = str(FREETYPE["port-version"])
    fields.update(changes)
    return "\n".join(f"{name}: {value}" for name, value in fields.items())


class SdkContractTests(unittest.TestCase):
    def test_manifest_version_and_profile_components(self):
        self.assertTrue(contract.project_version())
        for profile in contract.PROFILES:
            with self.subTest(profile=profile):
                expected = {"Core", "OpenGL", "FontDiscovery"}
                if not profile.startswith("macos-"):
                    expected.add("Window")
                self.assertEqual(set(contract.sdk_targets(profile)), expected)
        with self.assertRaises(SystemExit):
            contract.sdk_targets("unsupported-host")

    def test_package_identity_in_lf_and_crlf_records(self):
        triplet = "qigao-x64-windows-llvm-mingw"
        records = "\n\n".join((
            status("arm64-linux"),
            status(triplet, Feature="png", Abi="feature-abi"),
            status(triplet),
        ))
        expected = {"version": FREETYPE["version"], "port_version": FREETYPE["port-version"], "abi": "test-abi"}
        self.assertEqual(contract.freetype_identity(records, triplet), expected)
        self.assertEqual(contract.freetype_identity(records.replace("\n", "\r\n"), triplet), expected)

    def test_rejects_missing_duplicate_and_mismatched_core(self):
        triplet = "arm64-linux"
        core = status(triplet)
        invalid = (
            status("x64-linux"), core + "\n\n" + core,
            status(triplet, Version="unexpected"),
            status(triplet, **{"Port-Version": str(FREETYPE["port-version"] + 1)}),
            status(triplet, Status="install ok unpacked"),
        )
        for index, record in enumerate(invalid):
            with self.subTest(index=index), self.assertRaises(SystemExit):
                contract.freetype_identity(record, triplet)
