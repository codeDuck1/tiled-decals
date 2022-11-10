##
## Auto Generated makefile by CodeLite IDE
## any manual changes will be erased      
##
## Release
ProjectName            :=ispc_texcomp
ConfigurationName      :=Release
WorkspaceConfiguration :=Release
WorkspacePath          :=/home/forge/Desktop/The-Forge/Common_3/Tools/AssetPipeline/Linux
ProjectPath            :=/home/forge/Desktop/The-Forge/Common_3/Tools/ThirdParty/OpenSource/ISPCTextureCompressor/Linux
IntermediateDirectory  :=$(WorkspacePath)/$(ProjectName)/Release
OutDir                 := $(IntermediateDirectory)
CurrentFileName        :=
CurrentFilePath        :=
CurrentFileFullPath    :=
User                   :=forgemanjaro
Date                   :=12/10/22
CodeLitePath           :=/home/forge/.codelite
LinkerName             :=/usr/bin/g++
SharedObjectLinkerName :=/usr/bin/g++ -shared -fPIC
ObjectSuffix           :=.o
DependSuffix           :=.o.d
PreprocessSuffix       :=.i
DebugSwitch            :=-g 
IncludeSwitch          :=-I
LibrarySwitch          :=-l
OutputSwitch           :=-o 
LibraryPathSwitch      :=-L
PreprocessorSwitch     :=-D
SourceSwitch           :=-c 
OutputDirectory        :=$(IntermediateDirectory)
OutputFile             :=$(IntermediateDirectory)/lib$(ProjectName).a
Preprocessors          :=
ObjectSwitch           :=-o 
ArchiveOutputSwitch    := 
PreprocessOnlySwitch   :=-E
ObjectsFileList        :="ispc_texcomp.txt"
PCHCompileFlags        :=
MakeDirCommand         :=mkdir -p
LinkOptions            :=  -l:kernel_astc_ispc.o -l:kernel_astc_ispc_sse2.o -l:kernel_astc_ispc_avx.o -l:kernel_ispc.o -l:kernel_ispc_sse2.o -l:kernel_ispc_sse4.o -l:kernel_ispc_avx.o 
IncludePath            :=  $(IncludeSwitch). $(IncludeSwitch). 
IncludePCH             := 
RcIncludePath          := 
Libs                   := 
ArLibs                 :=  
LibPath                := $(LibraryPathSwitch). $(LibraryPathSwitch)$(ProjectPath)/../ispc_texcomp $(LibraryPathSwitch)$(IntermediateDirectory) 

##
## Common variables
## AR, CXX, CC, AS, CXXFLAGS and CFLAGS can be overridden using an environment variable
##
AR       := /usr/bin/ar rcu
CXX      := /usr/bin/g++
CC       := /usr/bin/gcc
CXXFLAGS :=   $(Preprocessors)
CFLAGS   :=   $(Preprocessors)
ASFLAGS  := 
AS       := /usr/bin/as


##
## User defined environment variables
##
CodeLiteDir:=/usr/share/codelite
Objects0=$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(ObjectSuffix) $(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(ObjectSuffix) 



Objects=$(Objects0) 

##
## Main Build Targets 
##
.PHONY: all clean PreBuild PrePreBuild PostBuild MakeIntermediateDirs
all: $(IntermediateDirectory) $(OutputFile)

$(OutputFile): $(Objects)
	@$(MakeDirCommand) $(@D)
	@echo "" > $(IntermediateDirectory)/.d
	@echo $(Objects0)  > $(ObjectsFileList)
	$(AR) $(ArchiveOutputSwitch)$(OutputFile) @$(ObjectsFileList)
	@$(MakeDirCommand) "/home/forge/Desktop/The-Forge/Common_3/Tools/AssetPipeline/Linux/.build-release"
	@echo rebuilt > "/home/forge/Desktop/The-Forge/Common_3/Tools/AssetPipeline/Linux/.build-release/ispc_texcomp"

MakeIntermediateDirs:
	@test -d $(WorkspacePath)/$(ProjectName)/Release || $(MakeDirCommand) $(WorkspacePath)/$(ProjectName)/Release


$(WorkspacePath)/$(ProjectName)/Release:
	@test -d $(WorkspacePath)/$(ProjectName)/Release || $(MakeDirCommand) $(WorkspacePath)/$(ProjectName)/Release
PrePreBuild: $(ProjectPath)/../ispc_texcomp/kernel.ispc
ISPC_ARCH ?= x86-64
	ISPC_TARGETS ?= sse2,avx
	ISPC_OBJS ?= sse2 avx
	ARCH_CXXFLAGS ?= -msse2
	ISPCDIR =$(ProjectPath)/../ispc_texcomp
	OUTDIR =$(IntermediateDirectory)
	ISPC =$(ProjectPath)/../ISPC/linux/ispc
	ISPC_FLAGS =--woff -O2 --arch=$(ISPC_ARCH) --target=$(ISPC_TARGETS) --opt=fast-math --pic
	ISPC_INPUT_FILE=$(ProjectPath)/../ispc_texcomp/kernel

PrePreBuild:
	@mkdir -p $(OUTDIR)
	$(ISPC) $(ISPC_FLAGS) -o $(OUTDIR)/kernel_ispc.o -h $(ISPCDIR)/kernel_ispc.h $(ISPC_INPUT_FILE).ispc
	$(ISPC) $(ISPC_FLAGS) -o $(OUTDIR)/kernel_astc_ispc.o -h $(ISPCDIR)/kernel_astc_ispc.h $(ISPC_INPUT_FILE)_astc.ispc

PreBuild:


##
## Objects
##
$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(ObjectSuffix): ../ispc_texcomp/ispc_texcomp_astc.cpp
	@$(CXX) $(CXXFLAGS) $(IncludePCH) $(IncludePath) -MG -MP -MT$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(ObjectSuffix) -MF$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(DependSuffix) -MM ../ispc_texcomp/ispc_texcomp_astc.cpp
	$(CXX) $(IncludePCH) $(SourceSwitch) "/home/forge/Desktop/The-Forge/Common_3/Tools/ThirdParty/OpenSource/ISPCTextureCompressor/ispc_texcomp/ispc_texcomp_astc.cpp" $(CXXFLAGS) $(ObjectSwitch)$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(ObjectSuffix) $(IncludePath)
$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(PreprocessSuffix): ../ispc_texcomp/ispc_texcomp_astc.cpp
	$(CXX) $(CXXFLAGS) $(IncludePCH) $(IncludePath) $(PreprocessOnlySwitch) $(OutputSwitch) $(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp_astc.cpp$(PreprocessSuffix) ../ispc_texcomp/ispc_texcomp_astc.cpp

$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(ObjectSuffix): ../ispc_texcomp/ispc_texcomp.cpp
	@$(CXX) $(CXXFLAGS) $(IncludePCH) $(IncludePath) -MG -MP -MT$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(ObjectSuffix) -MF$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(DependSuffix) -MM ../ispc_texcomp/ispc_texcomp.cpp
	$(CXX) $(IncludePCH) $(SourceSwitch) "/home/forge/Desktop/The-Forge/Common_3/Tools/ThirdParty/OpenSource/ISPCTextureCompressor/ispc_texcomp/ispc_texcomp.cpp" $(CXXFLAGS) $(ObjectSwitch)$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(ObjectSuffix) $(IncludePath)
$(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(PreprocessSuffix): ../ispc_texcomp/ispc_texcomp.cpp
	$(CXX) $(CXXFLAGS) $(IncludePCH) $(IncludePath) $(PreprocessOnlySwitch) $(OutputSwitch) $(IntermediateDirectory)/up_ispc_texcomp_ispc_texcomp.cpp$(PreprocessSuffix) ../ispc_texcomp/ispc_texcomp.cpp


-include $(IntermediateDirectory)/*$(DependSuffix)
##
## Clean
##
clean:
	$(RM) -r $(WorkspacePath)/$(ProjectName)/Release/


