cmake_minimum_required(VERSION 3.21)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin" AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET
   AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum macOS deployment version")
endif()
project(OwlOfficeSpreadsheet VERSION 0.6.0 LANGUAGES CXX)

find_package(Qt6 6.10 REQUIRED COMPONENTS Concurrent Widgets Xml PrintSupport)
find_package(LibArchive QUIET)
find_package(Iconv QUIET)
set(QT_I18N_SOURCE_LANGUAGE zh-Hans)
qt_standard_project_setup()

add_library(owloffice_spreadsheet_core STATIC
    src/ui/UiLanguage.cpp
    src/model/CellAddress.cpp
    src/model/Cell.cpp
    src/model/CellInput.cpp
    src/model/HomeFormats.cpp
    src/model/DataValidation.cpp
    src/model/Sheet.cpp
    src/model/Workbook.cpp
    src/model/WorkbookLinks.cpp
    src/model/ChartData.cpp
    src/model/NumberFormat.cpp
    src/formula/References.cpp
    src/formula/FormulaEngine.cpp
    src/formula/FunctionCatalog.cpp
    src/formula/FormulaAssistance.cpp
    src/io/WorkbookReadProgress.cpp
    src/io/WorkbookDraft.cpp
    src/io/zip/ZipPackage.cpp
    src/io/xlsx/XlsxFile.cpp
    src/io/xlsx/XlsxValueSave.cpp
    src/io/xlsx/XlsxHome.cpp
    src/io/xlsx/XlsxPictures.cpp
    src/io/xlsx/XlsxCharts.cpp
    src/io/xlsx/XlsxPrintSettings.cpp
    src/io/xlsx/XlsxLinks.cpp
    src/io/xlsx/XlsxStyles.cpp
    src/io/csv/DelimitedText.cpp
    src/io/csv/CsvFile.cpp
    src/io/xls/XlsCompoundFile.cpp
    src/io/xls/XlsRecords.cpp
    src/io/xls/XlsFormula.cpp
    src/io/xls/XlsStyles.cpp
    src/io/xls/XlsFile.cpp
)
target_compile_features(owloffice_spreadsheet_core PUBLIC cxx_std_20)
target_include_directories(owloffice_spreadsheet_core PUBLIC src)
target_link_libraries(owloffice_spreadsheet_core PUBLIC Qt6::Gui PRIVATE Qt6::Xml)
if(Iconv_FOUND)
    target_link_libraries(owloffice_spreadsheet_core PRIVATE Iconv::Iconv)
    target_compile_definitions(owloffice_spreadsheet_core PRIVATE OWLOFFICE_CSV_GB18030)
endif()
if(LibArchive_FOUND)
    target_link_libraries(owloffice_spreadsheet_core PRIVATE LibArchive::LibArchive)
elseif(APPLE)
    find_library(APPLE_LIBARCHIVE archive REQUIRED)
    target_link_libraries(owloffice_spreadsheet_core PRIVATE "${APPLE_LIBARCHIVE}")
    target_compile_definitions(owloffice_spreadsheet_core PRIVATE SHEET_USE_APPLE_LIBARCHIVE)
else()
    message(FATAL_ERROR "Install the libarchive development package to build OwlOfficeSpreadsheet.")
endif()

add_library(owloffice_spreadsheet_widgets STATIC
    src/editor/HomeEditing.cpp
    src/editor/InsertEditing.cpp
    src/editor/ChartEditing.cpp
    src/editor/DataEditing.cpp
    src/editor/DataValidationEditing.cpp
    src/editor/ViewEditing.cpp
    src/editor/PrintEditing.cpp
    src/editor/ChartPainter.cpp
    src/editor/FormulaEditing.cpp
    src/editor/NameEditing.cpp
    src/editor/FormulaAssist.cpp
    src/editor/WorkbookLinkEditing.cpp
    src/editor/ContextMenus.cpp
    src/editor/FrozenPanes.cpp
    src/editor/SheetBorders.cpp
    src/editor/SheetModel.cpp
    src/editor/SheetView.cpp
    src/editor/SheetSelection.cpp
    src/editor/SpreadsheetEditor.cpp
    src/ui/print/SheetPrint.cpp
    src/ui/ribbon/Ribbon.cpp
    src/ui/ribbon/RibbonMenus.cpp
    src/ui/ribbon/FontFamilyNames.cpp
    src/ui/ribbon/HomeRibbon.cpp
    src/ui/ribbon/FormulaRibbon.cpp
    src/ui/ribbon/DataRibbon.cpp
    src/ui/ribbon/ViewRibbon.cpp
    src/ui/ribbon/BorderMenus.cpp
    src/ui/ribbon/RibbonScrollArea.cpp
    src/ui/ribbon/ChoiceMenus.cpp
    src/ui/ribbon/ColorMenus.cpp
    src/ui/window/MainWindow.cpp
    src/ui/window/DraftRecovery.cpp
)
target_link_libraries(owloffice_spreadsheet_widgets PUBLIC owloffice_spreadsheet_core Qt6::Widgets PRIVATE Qt6::Concurrent Qt6::PrintSupport)

file(GLOB ribbon_icons CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/ribbon/*.png")
qt_add_resources(owloffice_spreadsheet_widgets spreadsheet_ribbon
    PREFIX "/ribbon"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/resources/ribbon"
    FILES ${ribbon_icons} resources/ribbon/LICENSE
)

qt_add_executable(OwlOfficeSpreadsheet WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(OwlOfficeSpreadsheet PRIVATE owloffice_spreadsheet_widgets)
target_compile_definitions(OwlOfficeSpreadsheet PRIVATE OWLOFFICE_SPREADSHEET_VERSION="${PROJECT_VERSION}")
if(APPLE)
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(spreadsheet_minimum_system_version
            "<key>LSMinimumSystemVersion</key><string>${CMAKE_OSX_DEPLOYMENT_TARGET}</string>")
    endif()
    set(spreadsheet_app_icon resources/macos/OwlOfficeSpreadsheet.icns)
    set_source_files_properties(${spreadsheet_app_icon} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(OwlOfficeSpreadsheet PRIVATE ${spreadsheet_app_icon})
endif()
set_target_properties(OwlOfficeSpreadsheet PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "OwlOfficeSpreadsheet"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.humpk.office.spreadsheet"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE "OwlOfficeSpreadsheet.icns"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resources/macos/Info.plist.in"
)

if(APPLE AND NOT CMAKE_GENERATOR STREQUAL "Xcode")
    add_custom_command(TARGET OwlOfficeSpreadsheet POST_BUILD
        COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:OwlOfficeSpreadsheet>"
        VERBATIM
    )
endif()

option(BUILD_TESTING "Build spreadsheet regression tests" OFF)
include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.10 REQUIRED COMPONENTS Test)
    qt_add_executable(spreadsheet_tests tests/SpreadsheetTests.cpp tests/SpreadsheetTests.h)
    target_link_libraries(spreadsheet_tests PRIVATE owloffice_spreadsheet_widgets Qt6::Test)
    add_test(NAME spreadsheet_tests COMMAND spreadsheet_tests)
    set_tests_properties(spreadsheet_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
