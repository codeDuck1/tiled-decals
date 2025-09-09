# Generates .vcxproj.filters files from .vcxproj which have filters based on the OS folder structure.

param(
    # Specify a single project file to process.
    [string]$ProjectFile,

    [string]$GitLabCommentFile,

    # Generate filters for all TF Visual Studio projects.
    [switch]$AllProjectFiles,

    # For use with -AllProjectFiles.
    # By default, will not create filters for projects that do not already have them.
    # This allows creating brand new filters files.
    [switch]$GenerateMissingFilters
)

$ErrorActionPreference = 'Continue'
$PSNativeCommandUseErrorActionPreference = $true

$script:ProjectReferencesMissingFile = $false

if (($GitLabCommentFile.Length -gt 0) -and -Not([System.IO.Path]::IsPathRooted($GitLabCommentFile))) {
    $GitLabCommentFile = Join-Path (Get-Location) $GitLabCommentFile
}

if (($GitLabCommentFile.Length -gt 0) -and (Test-Path $GitLabCommentFile)) {
    Remove-Item $GitLabCommentFile
}

function TryRemovePrefix(
    [Parameter(Mandatory)][string]$string,
    [Parameter(Mandatory)][string]$prefix)
{
    if ($string -like "$prefix*") {
        $compiledFileName = $compiledFileName.Remove(0, $prefix.Length)
    }
}

function ProcessProjectFile(
    [Parameter(Mandatory)]
    [string]$ProjectFile
) {
    $ErrorActionPreference = "Continue"
    Write-Host -ForegroundColor Green "Processing $ProjectFile"

    ####################################
    # Read all lists of compiled files #
    ####################################
    $projContent = Get-Content $ProjectFile

    $projXml = [xml]($projContent)

    $ErrorActionPreference = "Stop"

    $compiledFiles = [ordered]@{}
    function CollectFiles([string]$TypeName) {
        foreach ($file in $projXml.Project.ItemGroup.$TypeName.Include) {  # c/cpp files
            if (($null -ne $file) -and ($file.Length -gt 0)) {
                $compiledFiles[$file] = $TypeName
            }
        }
    }

    $FileTypes = @(
        "ClCompile",        # c/cpp files
        "ClInclude",        # h files
        "FSLShader",        # fsl files
        "CustomBuild",      # custom build files
        "ResourceCompile",  # .rc files
        "Image",            # icon files
        "None"              # Files that don't get compiled but still show up in the project. eg scripts
    )

    foreach ($TypeName in $FileTypes) {
        CollectFiles($TypeName)
    }

    $rootFilterGuid = [guid]::NewGuid()
    $filterChildCount = @{}
    $filterUseCount = @{}
    $filters = [ordered]@{}
    $typeFilters = [ordered]@{}
    $typeFilters["ClCompile"] = "Source"
    $typeFilters["ClInclude"] = "Headers"
    $typeFilters["FSLShader"] = "FSLShaders"
    $typeFilters["Scripts"] = "Scripts"
    $typeFilters["Materials"] = "Materials"
    $typeFilters["None"] = "Misc"
    $typeFilters["CustomBuild"] = "Misc"
    $typeFilters["ResourceCompile"] = "Misc"
    $typeFilters["Image"] = "Misc"

    function GetOrCreateFilter {
        param([Parameter(Mandatory)][string]$filterName)

        $isNewFilter = $false
        if (-Not($filters.Contains($filterName))) {

            $filterGuid = [guid]::NewGuid()
            Write-Debug "Created new filter GUID $filterGuid for $filterName"

            $filters[$filterName] = $filterGuid
            $filterChildCount[$filterGuid] = 0
            $isNewFilter = $true
        } else {
            $filterGuid = $filters[$filterName]
        }

        $filterUseCount[$filterGuid] = $filterUseCount[$filterGuid] + 1

        $parentFilterGuid = $rootFilterGuid
        
        $lastSlash = $filterName.LastIndexOf("\")
        if ($lastSlash -gt 0) {
            $parentFilterName = $filterName.Substring(0, $lastSlash)
            $parentFilterGuid = GetOrCreateFilter -FilterName $parentFilterName
        }

        if ($isNewFilter) {
            $filterChildCount[$parentFilterGuid] = $filterChildCount[$parentFilterGuid] + 1
        }

        return $filterGuid
    }

    # Try to get the original vcxproj filters file so we can look up and reuse existing GUIDs
    $oldFilters = @{}
    if (Test-Path "$ProjectFile.filters") {
        $existingFiltersXml = [xml](Get-Content "$ProjectFile.filters")
        $existingFilters = $existingFiltersXml.Project.ItemGroup.Filter
        Write-Debug "Loading $($existingFilters.Length) existing project filters"

        foreach ($existingFilter in $existingFilters) {
            if (($null -eq $existingFilter) -or ($null -eq $existingFilter.Attributes)) {
                continue
            }

            $filterGuid = [guid]($existingFilter["UniqueIdentifier"].InnerText)
            $filterName = $existingFilter.Attributes["Include"].Value
            $oldFilters[$filterName] = $filterGuid
        }
    }

    $filteredFiles = [ordered]@{}

    $newDoc = New-Object System.Xml.XmlDocument
    $newDoc.LoadXml('<?xml version="1.0" encoding="utf-8"?>
    <Project ToolsVersion="4.0" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
    </Project>
    ')

    $projectElem = $newDoc.Project
    $rootNS = $projectElem.NamespaceURI
    $projDir = [System.IO.Path]::GetFileNameWithoutExtension($ProjectFile)
    $projectPath = [System.IO.Path]::GetFullPath([System.IO.Path]::GetDirectoryName($ProjectFile))
    $theForgePath = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot ".."))

    $tfOuterDir = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "../.."))
    Write-Verbose "Project Dir = $projDir ($projectPath)"

    $thisProjectReferencesMissingFile = $false

    # Associate files with filters, creating filters as needed
    foreach ($compiledFile in $compiledFiles.GetEnumerator()) {
        $compiledFileName = [string]$compiledFile.Key
        $compiledFileNameOriginal = $compiledFileName
        Write-Verbose $compiledFileNameOriginal

        $compiledFileName = $compiledFileName.Replace("`$(ProjectDir)", "$projectPath\")
        $compiledFileName = $compiledFileName.Replace("`$(TheForgeRoot)", "$theForgePath\")

        if (($compiledFileName -like "*`$(SCE_PROSPERO_SDK_DIR)*") -or ($compiledFileName -like "*`$(SCE_ORBIS_SDK_DIR)*")) {
            $compiledFileName = $compiledFileName.Replace("`$(SCE_PROSPERO_SDK_DIR)", "ProsperoSDK")
            $compiledFileName = $compiledFileName.Replace("`$(SCE_ORBIS_SDK_DIR)", "OrbisSDK")
        } else {
            # Get absolute path to the current file, resolved relative to the project dir
            try
            {
                Push-Location $projectPath
                $compiledFileName = (Get-Item $compiledFileName).FullName
            }
            catch {
                Write-Warning $_
                Write-Warning "Skipping $compiledFileNameOriginal"
                
                if ($GitLabCommentFile.Length -gt 0) {
                    if (-Not($script:ProjectReferencesMissingFile)) {
                        Write-Warning "Project(s) reference files that do not exist on disk: $compiledFileNameOriginal"
                        Add-Content $GitLabCommentFile "Project(s) reference files that do not exist on disk:"
                    }

                    if (-Not($thisProjectReferencesMissingFile)) {
                        Add-Content $GitLabCommentFile "`n<details><summary>${ProjectFile}:</summary>`n`n``````"
                    }

                    Add-Content $GitLabCommentFile "$compiledFileNameOriginal"
                }
                
                $script:ProjectReferencesMissingFile = $true
                $thisProjectReferencesMissingFile = $true

                continue
            }
            finally
            {
                Pop-Location
            }
            
            # Get the path resolve to the directory containing The-Forge
            try {
                Push-Location $tfOuterDir
                $compiledFileName = Resolve-Path -Path $compiledFileName -Relative
            }
            finally {
                Pop-Location
            }
        }

        if ($compiledFileName -like ".\*") {
            $compiledFileName = $compiledFileName.Substring(2)
        }

        Write-Debug "$compiledFileNameOriginal -> $compiledFileName"

        $folderName = ""
        if ($projectPath.Contains("Libraries") -or ($projectPath.Contains("Common_3") -and -not($projectPath.Contains("RemoteServer")))) {
            #Use the full directory structure for Library filters
            $lastSlashIndex = $compiledFileName.LastIndexOf("\")
            if ($lastSlashIndex -lt 0) {
                Write-Warning "`tNo filter for file $compiledFileName"
                continue   # No filter for this file
            }
            $folderName = $compiledFileName.Substring(0, $lastSlashIndex)
        }
        else {
            #Use the flat directory structure for Example filters
            $typeName = $compiledFiles[$compiledFileNameOriginal]
            #Files categorized as "None" can be any kind of asset i.e Script, Materials etc.
            if ($typeName -eq "None") {
                $extensionType = [System.IO.Path]::GetExtension($compiledFileName)
                switch ($extensionType) {
                    ".lua" { $typeName = "Scripts"}
                    ".fmat" { $typeName = "Materials"}
                    Default { $typeName = "None"}
                }
            }
            $folderName = $typeFilters[$typeName]

            if ($compiledFileNameOriginal.contains("Common_3")) {
                $folderName = "$folderName\Shared"
            }
        }

        $filterGuid = GetOrCreateFilter($folderName)
        $filteredFiles[[string]$compiledFile.Key] = @{
            filterGuid = $filterGuid
            nodeType = $compiledFile.Value
        }

        $filterChildCount[$filterGuid] = $filterChildCount[$filterGuid] + 1
    }

    if ($thisProjectReferencesMissingFile -and ($GitLabCommentFile.Length -gt 0)) {
        Add-Content $GitLabCommentFile "```````n</details>`n"
    }

    # Remove unreferenced filters
    $newFiltersTemp = [ordered]@{}
    foreach ($filter in $filters.GetEnumerator()) {
        if ($filterUseCount[$filter.Value] -le 0) {
            # Unused filter

            # Remove dangling references to the root filter
            if (-Not($filter.Key.Contains("\"))) {
                # No backslashes so it must be at the root
                $filterChildCount[$rootFilterGuid] -= 1
            }

            continue
        }

        $newFiltersTemp[$filter.Key] = $filter.Value
    }
    $filters = $newFiltersTemp

    # Remove folders from the beginning of the filter names, until we have > 1 file at the root
    while ($filterChildCount[$rootFilterGuid] -le 1) {

        # Look for the child as a file
        $foundChildFile = $false
        foreach ($file in $filteredFiles.GetEnumerator()) {
            if ($file.Value.filterGuid -eq $rootFilterGuid) {
                $foundChildFile = $true;
                break;
            }
        }

        if ($foundChildFile) {
            # Only 1 file in this project, and it's now at the root.
            break;
        }

        # Look for the child as a filter by finding the shortest filter name that isn't currently the root
        [string]$newRootFilterName = $null
        foreach ($filter in $filters.GetEnumerator()) {

            # Write-Debug "filter: $filter, $($filter.Key.Length)"
            if ([string]::IsNullOrWhiteSpace($newRootFilterName) -or ($filter.Key.Length -lt $newRootFilterName.Length)) {
                $newRootFilterName = $filter.Key
            }
        }

        Write-Debug "Changing root filter to $newRootFilterName"
        $rootFilterGuid = $filters[$newRootFilterName]  # Update global root filter guid
        $filters.Remove($newRootFilterName)             # Remove the new root filter from the list

        # Strip off everything up to and including the first slash in all filter names
        $newFilters = [ordered]@{}
        foreach ($filter in $filters.GetEnumerator()) {
            [string]$oldName = $filter.Key
            $newName = $oldName.Substring($oldName.IndexOf("\") + 1)
            Write-Debug "Stripping parent off of `"$oldName`" -> `"$newName`""
            $newFilters[$newName] = $filter.Value
        }

        $filters = $newFilters
    }

    # Replace new GUIDs with old GUIDs if they have matching names, 
    # so we don't always modify files if run multiple times in a row.
    $newFiltersTemp = [ordered]@{}
    foreach ($newFilter in $filters.GetEnumerator()) {
        $foundOldFilter = $false
        foreach ($oldFilter in $oldFilters.GetEnumerator()) {
            if ($newFilter.Key -eq $oldFilter.Key) {

                $guidToReplace = $newFilter.Value
                $replacementGuid = $oldFilter.Value

                $newFiltersTemp[$newFilter.Key] = $replacementGuid
                
                $filterChildCount[$replacementGuid] = $filterChildCount[$guidToReplace]
                $filterChildCount.Remove($guidToReplace)

                $filterUseCount[$replacementGuid] = $filterUseCount[$guidToReplace]
                $filterUseCount.Remove($guidToReplace)

                foreach ($file in $filteredFiles.GetEnumerator()) {
                    if ($file.Value.filterGuid -eq $guidToReplace) {
                        $file.Value.filterGuid = $replacementGuid
                    }
                }

                $foundOldFilter = $true
                break
            }
        }

        if (-Not($foundOldFilter)) {
            # No old filter GUID found
            $newFiltersTemp[$newFilter.Key] = $filters[$newFilter.Key]
        }
    }
    $filters = $newFiltersTemp

    # Create Filters XML
    $filtersGroup = $newDoc.CreateElement("ItemGroup", $rootNS)
    $filtersGroup.RemoveAttribute("xmlns")
    $projectElem.AppendChild($filtersGroup) | Out-Null
    Write-Debug "Filter `"<root>`" has $($filterChildCount[$rootFilterGuid]) children"
    foreach ($filter in $filters.GetEnumerator()) {
        Write-Debug "Filter `"$($filter.Key)`" has $($filterUseCount[$filter.Value]) uses and $($filterChildCount[$filter.Value]) children"

        $filterNode = $newDoc.CreateElement("Filter", $rootNS)

        $filterNameAttrib = $newDoc.CreateAttribute("Include")
        $filterNameAttrib.Value = $filter.Key

        $filterUIDNode = $newDoc.CreateElement("UniqueIdentifier", $rootNS)
        $filterUIDNode.InnerText = "{$($filter.Value)}"
        $filterNode.AppendChild($filterUIDNode) | Out-Null

        $filterNode.Attributes.Append($filterNameAttrib) | Out-Null
        $filtersGroup.AppendChild($filterNode) | Out-Null
    }

    # Create map of filter GUIDs to filter names
    $filterNames = @{}
    foreach ($filter in $filters.GetEnumerator()) {
        $filterNames[$filter.Value] = $filter.Key
    }

    # Create compiled files XML
    $filesGroup = $newDoc.CreateElement("ItemGroup", $rootNS)
    $projectElem.AppendChild($filesGroup) | Out-Null
    foreach ($filteredFile in $filteredFiles.GetEnumerator()) {
        $fileNode = $newDoc.CreateElement($filteredFile.Value.nodeType, $rootNS)
        $fileNodeAttrib = $newDoc.CreateAttribute("Include")
        $fileNodeAttrib.Value = $filteredFile.Key
        $fileNode.Attributes.Append($fileNodeAttrib) | Out-Null
        
        if (-Not($filteredFile.Value.filterGuid -eq [guid]::Empty -or $filteredFile.Value.filterGuid -eq $rootFilterGuid)) {
            $filterNode = $newDoc.CreateElement("Filter", $rootNS)
            $filterNode.InnerText = $filterNames[$filteredFile.Value.filterGuid]
            $fileNode.AppendChild($filterNode) | Out-Null
        }

        $filesGroup.AppendChild($fileNode) | Out-Null
    }

    $newDoc.Save("$ProjectFile.filters")
}

if ($AllProjectFiles) {
    if (($null -ne $ProjectFile) -and ($ProjectFile.Length -gt 0)) {
        throw "-AllProjectFiles and -ProjectFile are mutually exclusive"
    }
    if (-Not(Test-Path "$PSScriptRoot\..\..\Custom-Middleware")) {
        Write-Error " `n `n==========`nYou are missing Custom-Middleware. You need to git clone git@www.bytesmiths.dev:internal/public/Custom-Middleware.git next to the The-Forge directory, and it must be named Custom-Middleware.`n==========`n "
        throw "Custom-Middleware is missing"
    }
    if (-Not(Test-Path "$PSScriptRoot\..\..\Remote-Editor")) {
        Write-Error " `n `n==========`nYou are missing Remote-Editor. You need to git clone git@www.bytesmiths.dev:internal/public/Remote-Editor.git next to the The-Forge directory, and it must be named Remote-Editor.`n==========`n "
        throw "Remote-Editor is missing"
    }

    # The-Forge/
    try {
        Push-Location "$PSScriptRoot\..\"
        Get-ChildItem -ErrorAction Continue -Recurse *.vcxproj | Foreach-Object {
            $fullName = $_.FullName

            if ($GenerateMissingFilters -or (Test-Path "$fullName.filters")) {
                switch ($_.BaseName)
                {
                    # CMake projects
                    "ALL_BUILD" { return }
                    "INSTALL" { return }
                    "ZERO_CHECK" { return }

                    default { ProcessProjectFile $fullName }
                }
            }
        }
    }
    finally {
        Pop-Location
    }
    
    # Custom-Middleware
    try {
        Push-Location "$PSScriptRoot\..\..\Custom-Middleware"
        Get-ChildItem -ErrorAction Continue -Recurse *.vcxproj | Foreach-Object {
            $fullName = $_.FullName

            if ($GenerateMissingFilters -or (Test-Path "$fullName.filters")) {
                switch ($_.BaseName)
                {
                    # CMake projects
                    "ALL_BUILD" { return }
                    "INSTALL" { return }
                    "ZERO_CHECK" { return }

                    default { ProcessProjectFile $fullName }
                }
            }
        }
    }
    finally {
        Pop-Location
    }
    
    # Remote-Editor
    try {
        Push-Location "$PSScriptRoot\..\..\Remote-Editor"
        Get-ChildItem -ErrorAction Continue -Recurse *.vcxproj | Foreach-Object {
            $fullName = $_.FullName

            if ($GenerateMissingFilters -or (Test-Path "$fullName.filters")) {
                switch ($_.BaseName)
                {
                    # CMake projects
                    "ALL_BUILD" { return }
                    "INSTALL" { return }
                    "ZERO_CHECK" { return }

                    default { ProcessProjectFile $fullName }
                }
            }
        }
    }
    finally {
        Pop-Location
    }

} elseif (($null -eq $ProjectFile) -or ($ProjectFile.Length -le 0)) {
    throw "-ProjectFile or -AllProjectFiles must be specified"
} else {
    ProcessProjectFile $ProjectFile
}

if ($script:ProjectReferencesMissingFile -and -Not($GitLabCommentFile.Length -gt 0)) {
    Write-Error "Project(s) references one or more files that could not be found. Check log for warnings."
}