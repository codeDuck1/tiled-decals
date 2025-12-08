using System;
using Newtonsoft.Json;
using System.Text.Json;
using System.IO;
using System.Collections.Generic;
using System.Net;
using System.Text.RegularExpressions;
using System.Diagnostics;

namespace GPUCfgParser
{
    class Program
    {
        struct GPU
        {
            public String vendorid;
            public String deviceid;
            public String vendorname;
            public String devicename;
            public String devicetype;
            public String apiversion;
            public String driverversionraw;
            public String driverversion;
            public String osname;
            public String osversion;
            public String osarchitecture;
            public String headerversion;
            public String reportversion;
            public String url;
        }

        struct GPUBenchmarkEntry
        {
            public String gpuName;
            public String preset;
        }

        struct GPUEntry : IComparable<GPUEntry>
        {
            public String vendorId;
            public String deviceId;
            public String preset;
            public String vendorName;
            public String deviceName;
            public bool mapDeviceName;

            int IComparable<GPUEntry>.CompareTo(GPUEntry other)
            {
                return deviceId.CompareTo(other.deviceId);
            }
        }

        struct GPUVendor
        {
            public HashSet<String> ids;
            public HashSet<String> deviceIds;
            public List<GPUEntry> deviceEntries;
        }

        static Dictionary<String, GPUVendor> gpuVendorsPC = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsAndroid = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsApple = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsSteam = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsXbox = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsSony = new Dictionary<string, GPUVendor>();
        static Dictionary<String, GPUVendor> gpuVendorsSwitch = new Dictionary<string, GPUVendor>();

        static GPUVendor GetVendor(Dictionary<String, GPUVendor> vendors, String vendorName, String vendorId)
        {
            GPUVendor vendor;
            bool ret = vendors.TryGetValue(vendorName.ToLower(), out vendor);
            if (!ret)
            {
                vendor = new GPUVendor { deviceIds = new HashSet<string>(), deviceEntries = new List<GPUEntry>(), ids = new HashSet<string>() };
                vendors[vendorName.ToLower()] = vendor;
            }

            vendor.ids.Add(vendorId.ToLower());
            return vendor;
        }

        static GPUVendor GetVendor(String osName, String vendorName, String vendorId)
        {
            Dictionary<String, GPUVendor> vendors = null;
            osName = osName.ToLower();
            if (osName == "android")
            {
                vendors = gpuVendorsAndroid;
            }
            else if (osName == "ios" || osName == "macos" || osName == "osx")
            {
                vendors = gpuVendorsApple;
            }
            else
            {
                vendors = gpuVendorsPC;
            }

            return GetVendor(vendors, vendorName, vendorId);
        }

        static void AddDeviceEntry(GPUVendor vendor, GPUEntry entry)
        {
            if (vendor.deviceIds.Contains(entry.deviceId.ToLower()))
            {
                return;
            }
            vendor.deviceEntries.Add(entry);
            vendor.deviceIds.Add(entry.deviceId.ToLower());
        }

        static void AddDeviceEntry(Dictionary<String, GPUVendor> vendors, String vendorName, String deviceName, String vendorId, String deviceId, String preset, bool mapDeviceName = false)
        {
            GPUEntry entry = new GPUEntry { vendorId = vendorId, deviceId = deviceId, preset = preset, vendorName = vendorName, deviceName = deviceName, mapDeviceName = mapDeviceName };
            AddDeviceEntry(GetVendor(vendors, vendorName, vendorId), entry);
        }

        static void AddDeviceEntry(GPUVendor vendor, String vendorName, String deviceName, String vendorId, String deviceId, String preset, bool mapDeviceName = false)
        {
            GPUEntry entry = new GPUEntry { vendorId = vendorId, deviceId = deviceId, preset = preset, vendorName = vendorName, deviceName = deviceName, mapDeviceName = mapDeviceName };
            AddDeviceEntry(vendor, entry);
        }

        static void AddDeviceId(GPUVendor vendor, String deviceId)
        {
            vendor.deviceIds.Add(deviceId.ToLower());
        }

        static bool HasDeviceId(GPUVendor vendor, String deviceId)
        {
            return vendor.deviceIds.Contains(deviceId.ToLower());
        }

        static String GpuEntryStr(GPUEntry entry)
        {
            return String.Format("{0}; {1}; {2}; {3}{4}; {5}", entry.vendorId, entry.deviceId, entry.preset, entry.mapDeviceName ? "" : "#", entry.vendorName, entry.deviceName);
        }

        static void Main(string[] args)
        {
            //String notebookCheckUrl = "https://www.notebookcheck.net/Mobile-Graphics-Cards-Benchmark-List.844.0.html?type=&sort=&professional=0&deskornote=2&or=0&gpu_fullname=1";
            //String htmlCode = client.DownloadString(notebookCheckUrl);
            //htmlCode = htmlCode.ToLower();

            WebClient vkClient = new WebClient();
            vkClient.Headers.Add("User-Agent: Other");   // doesnt work without this line
            String vkDatabaseUrl = "https://vulkan.gpuinfo.org/api/v2/getreportlist.php";
            var vkTask = vkClient.DownloadStringTaskAsync(vkDatabaseUrl);

            WebClient intelClient = new WebClient();
            intelClient.Headers.Add("User-Agent: Other");   // doesnt work without this line
            String techCityUrl = "https://technical.city/en/video/rating";
            var techCityTask = intelClient.DownloadStringTaskAsync(techCityUrl);

            int notFound = 0;

            List<GPUBenchmarkEntry> gpuEntries = new List<GPUBenchmarkEntry>();

            // Previously filled database - Keep intact - Presets that are not UNDEFINED
            String[] files =
            {
                "pc_gpu.data",
                "android_gpu.data",
                "apple_gpu.data",
                "steamdeck_gpu.data",
                "xbox_gpu.data",
                "sony_gpu.data",
                "switch_gpu.data",
            };
            String[] defaultPresets =
            {
                "low",
                "low",
                "low",
                "office",
                "office",
                "office",
                "office",
            };

            Dictionary<String, GPUVendor>[] vendorList =
            {
                gpuVendorsPC,
                gpuVendorsAndroid,
                gpuVendorsApple,
                gpuVendorsSteam,
                gpuVendorsXbox,
                gpuVendorsSony,
                gpuVendorsSwitch,
            };
            for (int i = 0; i < files.Length; ++i)
            {
                StreamReader reader;
                try
                {
                    reader = new StreamReader(files[i]);
                }
                catch
                {
                    continue;
                }
                String data = reader.ReadToEnd();
                data = data.Replace("\r\n", "\n");
                String dataPattern = "(0x[A-Fa-f0-9]+); (0x[A-Fa-f0-9]+); ([A-Za-z_0-9]+); #([A-Za-z_0-9_ ]+); (.+)";
                MatchCollection dataCollection = new Regex(dataPattern).Matches(data);
                foreach (Match match in dataCollection)
                {
                    String vendorId = match.Groups[1].Value;
                    String deviceId = match.Groups[2].Value;
                    String preset = match.Groups[3].Value;
                    String vendorName = match.Groups[4].Value;
                    String deviceName = match.Groups[5].Value;
                    if (preset != "UNDEFINED")
                    {
                        AddDeviceEntry(GetVendor(vendorList[i], vendorName, vendorId), vendorName, deviceName, vendorId, deviceId, preset);
                    }
                }
                reader.Close();
            }

            // Steam
            AddDeviceEntry(gpuVendorsSteam, "AMD", "AMD Custom GPU 0405 (RADV VANGOGH)", "0x1002", "0x163F", "medium");

            // Sony
            AddDeviceEntry(gpuVendorsSony, "Sony", "Playstation 4", "0x6FCD", "0x1", "medium");
            AddDeviceEntry(gpuVendorsSony, "Sony", "Playstation 4 Pro", "0x6FCD", "0x2", "medium");
            AddDeviceEntry(gpuVendorsSony, "Sony", "Playstation 5", "0x6FCD", "0x3", "high");

            // Xbox
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox One", "0x7A0D", "0x1", "low");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox One S", "0x7A0D", "0x2", "low");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox One X", "0x7A0D", "0x3", "medium");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox One XDevkit", "0x7A0D", "0x4", "medium");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox Scarlett Lockhart", "0x7A0D", "0x5", "medium");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox Scarlett Anaconda", "0x7A0D", "0x6", "high");
            AddDeviceEntry(gpuVendorsXbox, "Microsoft", "Xbox Scarlett Devkit", "0x7A0D", "0x7", "high");

            // Switch
            AddDeviceEntry(gpuVendorsSwitch, "NVIDIA", "NVIDIA Tegra/Nintendo Switch (nvgpu)", "0x10DE", "0x92BB03D7", "low");

            // Apple A
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A8 GPU", "0x106B", "0x1001", "verylow", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A9 GPU", "0x106B", "0x1002", "verylow", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A9X GPU", "0x106B", "0x1003", "verylow", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A10 GPU", "0x106B", "0x1004", "verylow", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A10X GPU", "0x106B", "0x1005", "verylow", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A11 GPU", "0x106B", "0x1006", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A12 GPU", "0x106B", "0x1007", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A12X GPU", "0x106B", "0x1008", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A12Z GPU", "0x106B", "0x1009", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A13 GPU", "0x106B", "0x100A", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A14 GPU", "0x106B", "0x100B", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A15 GPU", "0x106B", "0x100C", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A16 GPU", "0x106B", "0x100D", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A17 Pro GPU", "0x106B", "0x100E", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A18 GPU", "0x106B", "0x100F", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A18 Pro GPU", "0x106B", "0x1010", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A19 GPU", "0x106B", "0x1011", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple A19 Pro GPU", "0x106B", "0x1012", "medium", true);

            // Apple M
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M1", "0x106B", "0x0001", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M1 GPU", "0x106B", "0x0002", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M1 Pro", "0x106B", "0x0003", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M1 Max", "0x106B", "0x0004", "low", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M1 Ultra", "0x106B", "0x0005", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M2", "0x106B", "0x0006", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M2 GPU", "0x106B", "0x0007", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M2 Pro", "0x106B", "0x0008", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M2 Max", "0x106B", "0x0009", "medium", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M2 Ultra", "0x106B", "0x000A", "high", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M3", "0x106B", "0x000B", "high", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M3 GPU", "0x106B", "0x000C", "high", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M3 Pro", "0x106B", "0x000D", "ultra", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M3 Max", "0x106B", "0x000E", "ultra", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M4", "0x106B", "0x000F", "high", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M4 GPU", "0x106B", "0x0010", "high", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M4 Pro", "0x106B", "0x0011", "ultra", true);
            AddDeviceEntry(gpuVendorsApple, "Apple", "Apple M4 Max", "0x106B", "0x0012", "ultra", true);

            /*
             <tr data-id="2151" id="itemrow2151"><td class="rating_list_position"><a name="result2151" id="result2151"></a>475</td><td style=""><a href="https://technical.city/en/video/Radeon-HD-7790"><div class="rating_image_border" style="display: inline-block"><img src="./Graphics card ranked [2024 edition]_files/image(1)" class="item_photo" alt="AMD Radeon HD 7790" title="AMD Radeon HD 7790" style="width:38px;height:38px;object-fit: contain"></div><div class="space_between_item_image_and_title"></div>Radeon HD 7790</a></td><td><i class="icon-pc_2" title="desktop"><span>desktop</span></i>
             */
            String techCityPattern = "<tr data-id=\"(.+?)class=\"space_between_item_image_and_title\"></div>(.+)</a>(.+?)\n(.+?)\n([\t]+)(.+)</td><td>";
            techCityTask.Wait();
            MatchCollection techCityCollection = new Regex(techCityPattern).Matches(techCityTask.Result);
            foreach (Match entry in techCityCollection)
            {
                String gpuName = entry.Groups[2].Value;
                String ratingStr = entry.Groups[6].Value.Normalize();
                float rating = 0.0f;
                float.TryParse(ratingStr, out rating);
                String preset = "";
                if (rating >= 75.0f)
                {
                    preset = "ultra";
                }
                else if (rating >= 40.0f)
                {
                    preset = "high";
                }
                else if (rating >= 20.0f)
                {
                    preset = "medium";
                }
                else if (rating >= 10.0f)
                {
                    preset = "low";
                }
                else if (rating != 0.0f)
                {
                    preset = "verylow";
                }
                else
                {
                    preset = "office";
                }
                gpuEntries.Add(new GPUBenchmarkEntry { gpuName = gpuName.ToLower(), preset = preset });
            }

            //String gpuLinePattern = "<td class=\"specs poslabel\" style=\"background-color:#([A-Fa-f0-9]+);(.+?)</td><td class=\"specs fullname\">(.+?)</td></tr>";
            //MatchCollection gpuBenchmarkLines = new Regex(gpuLinePattern).Matches(htmlCode);
            //// Color to Preset
            //Dictionary<String, String> presets = new Dictionary<string, string>
            //    {
            //        { "93d15b", "ultra" }, // Green
            //        { "c5d15b", "high" }, // Sage greenish
            //        { "d1b15b", "medium" }, // Yellow brown
            //        { "ffea37", "low" }, // Yellow
            //        { "d1985b", "verylow" }, // Light brown
            //        { "d1695b", "office" }, // Red brown
            //    };
            //foreach (Match entry in gpuBenchmarkLines)
            //{
            //    String color = entry.Groups[1].Value;
            //    String specsFullName = entry.Groups[3].Value;
            //    String gpuName = specsFullName.ToLower();
            //    if (!gpuName.Contains("apple") &&
            //        !gpuName.Contains("mali") &&
            //        !gpuName.Contains("adreno") &&
            //        !gpuName.Contains("samsung") &&
            //        !gpuName.Contains("imgtec") &&
            //        !gpuName.Contains("powervr") &&
            //        !gpuName.Contains("nvidia"))
            //    {
            //        continue;
            //    }

            //    if (specsFullName[0] == '<')
            //    {
            //        String specsPattern = "<a href=(.+?)\">(.+)</a>";
            //        Match gpuNameCollection = new Regex(specsPattern).Match(specsFullName);
            //        gpuName = gpuNameCollection.Groups[2].Value;
            //    }
            //    else
            //    {
            //        gpuName = specsFullName;
            //    }
            //    gpuEntries.Add(new GPUBenchmarkEntry { gpuName = gpuName.ToLower(), preset = presets[color] });
            //}

            HashSet<String> supportedOS = new HashSet<string>
            {
                "windows",
                "android",
                "osx",
                "macos",
                "ios"
            };

            HashSet<String> supportedArch = new HashSet<string>
            {
                "x86_64",
                "arm64",
            };

            String[] ignoredGPUs =
            {
                "microsoft direct3d12",
                "mumu gl/vk",
                "swiftshader",
                "microsoft basic render driver",
                "radv",
            };

            String[] ignoredGPUsFullName =
            {
            };

            String[] ignoredVendors =
            {
                "apple", // Already filled Apple silicon GPUs above
                "broadcom inc.",
                "2021", // JUICE
                "19e5", // Maleeon
                "10002", // VeriSilicon
            };

            vkTask.Wait();
            String vkJson = vkTask.Result;
            if (vkJson == null || vkJson == "")
            {
                using StreamReader reader = new StreamReader("vk_gpu.json");
                vkJson = reader.ReadToEnd();
            }
            List<GPU> gpus = JsonConvert.DeserializeObject<List<GPU>>(vkJson);

            foreach (var gpu in gpus)
            {
                if (gpu.deviceid == "0x0")
                {
                    continue;
                }

                String os = gpu.osname.ToLower();
                String arch = gpu.osarchitecture.ToLower();
                String deviceName = gpu.devicename.ToLower();
                String vendorName = gpu.vendorname.ToLower();

                bool ignoreGPU = false;
                foreach (var ignored in ignoredGPUs)
                {
                    if (deviceName.Contains(ignored))
                    {
                        ignoreGPU = true;
                        break;
                    }
                }
                foreach (var ignored in ignoredGPUsFullName)
                {
                    if (deviceName == ignored)
                    {
                        ignoreGPU = true;
                        break;
                    }
                }
                foreach (var ignored in ignoredVendors)
                {
                    if (vendorName == ignored)
                    {
                        ignoreGPU = true;
                        break;
                    }
                }
                if (ignoreGPU || !supportedOS.Contains(os) || !supportedArch.Contains(arch))
                {
                    continue;
                }

                String deviceId = gpu.deviceid;

                GPUVendor vendor = GetVendor(gpu.osname, gpu.vendorname, gpu.vendorid);
                if (HasDeviceId(vendor, deviceId))
                {
                    continue;
                }

                GPUBenchmarkEntry overrideEntry = new GPUBenchmarkEntry();
                if (os == "android")
                {
                }
                else if (os == "ios" || os == "macos" || os == "osx")
                {
                }

                GPUBenchmarkEntry entry = overrideEntry.gpuName != null ? overrideEntry :
                    gpuEntries.Find(entry => entry.gpuName.Equals(deviceName));

                if (entry.gpuName == null)
                {
                    String[] tokens =
                    {
                        " (tm)",
                        "(tm)",
                        "(r)",
                        "amd",
                        "nvidia",
                        "intel",
                        "ati",
                        "(rev b)",
                        "(nvgpu)",
                        "gpu",
                        "maxwell ",
                        "kepler ",
                        "graphics",
                    };

                    String deviceCleanName = deviceName.Trim();
                    deviceCleanName = deviceCleanName.Replace("laptop gpu", "mobile");
                    deviceCleanName = deviceCleanName.Replace("with max-q design", "max-q");
                    deviceCleanName = deviceCleanName.Replace("with max-q", "max-q");
                    deviceCleanName = deviceCleanName.Replace("(pascal)", "pascal");
                    deviceCleanName = deviceCleanName.Replace("rtx a1000 6gb", "rtx a1000");
                    deviceCleanName = deviceCleanName.Replace("rtx a2000 8gb", "rtx a2000");
                    deviceCleanName = deviceCleanName.Replace("rtx a3000 12gb", "rtx a3000");
                    foreach (var token in tokens)
                    {
                        deviceCleanName = deviceCleanName.Replace(token, "");
                    }
                    int gbIndex = deviceCleanName.IndexOf("gb");
                    if (gbIndex != -1)
                    {
                        if (deviceCleanName[gbIndex - 1] != ' ')
                        {
                            deviceCleanName = deviceCleanName.Replace("gb", " gb");
                        }
                    }
                    deviceCleanName = deviceCleanName.Trim();
                    entry = gpuEntries.Find(entry => entry.gpuName.Equals(deviceCleanName));
                    if (entry.gpuName == null)
                    {
                        ++notFound;
                        entry = new GPUBenchmarkEntry { gpuName = gpu.devicename, preset = "UNDEFINED" };
                        Console.WriteLine("Could not find preset for device {0} | {1} | {2} | {3} | {4} | {5}", deviceId, gpu.vendorid, gpu.vendorname, gpu.devicename, gpu.osname, gpu.osarchitecture);
                    }
                }

                AddDeviceEntry(vendor, gpu.vendorname, gpu.devicename, gpu.vendorid, deviceId, entry.preset);
            }

            for (int i = 0; i < files.Length; ++i)
            {
                StreamWriter writer = new StreamWriter(files[i]);
                var vendors = vendorList[i];

                writer.WriteLine("version: 0.2");
                writer.WriteLine("#Possible Classfications for Preset: ultra; high; medium; low; verylow; office");
                writer.WriteLine("#Sources:");
                writer.WriteLine("#" + techCityUrl);
                //writer.WriteLine("#" + notebookCheckUrl);
                writer.WriteLine("#" + vkDatabaseUrl);
                writer.WriteLine();
                writer.WriteLine("BEGIN_DEFAULT_CONFIGURATION;");
                writer.WriteLine("#if the gpu doesn't exist in the GPU_LIST use this instead");
                writer.WriteLine("DefaultPresetLevel; {0};", defaultPresets[i]);
                writer.WriteLine("END_DEFAULT_CONFIGURATION;");
                writer.WriteLine();

                writer.WriteLine("BEGIN_VENDOR_LIST;");
                foreach (var vendor in vendors)
                {
                    String vendorListStr = vendor.Key + ";";
                    foreach (var id in vendor.Value.ids)
                    {
                        vendorListStr += " " + id + ";";
                    }
                    writer.WriteLine(vendorListStr);
                }
                writer.WriteLine("END_VENDOR_LIST;");
                writer.WriteLine();

                writer.WriteLine("#VendorID; DeviceID; Preset; #Device comments");
                writer.WriteLine();

                writer.WriteLine("BEGIN_GPU_LIST;");
                foreach (var vendor in vendors)
                {
                    writer.WriteLine("#" + vendor.Key);
                    vendor.Value.deviceEntries.Sort();
                    foreach (var entry in vendor.Value.deviceEntries)
                    {
                        writer.WriteLine(GpuEntryStr(entry));
                    }

                    writer.WriteLine();
                }

                writer.WriteLine("END_GPU_LIST;");
                writer.WriteLine();

                writer.Close();
            }

            Console.WriteLine("Finished generating gpu.data. Entries not found {0}", notFound);
        }
    }
}
