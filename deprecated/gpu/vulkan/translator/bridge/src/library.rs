// SPDX-License-Identifier: GPL-2.0-or-later
//! Libraries and functions: the translator's own, with what Metal's functions keep beside them.

use crate::abi::Xm2vConstant;
use crate::device::Device;
use crate::support::{copy_str, failed, get, guard, made, raw_enum, release, slice, string};
use metal2vulkan::library::{FunctionConstantValue, FunctionConstantValues, FunctionStage, LibraryType};
use metal2vulkan::metal::{DataType, FunctionOptions};
use metal2vulkan::pipeline::{FunctionDescriptor, LinkedFunction, LinkedFunctions};
use metal2vulkan::Budget;
use std::ffi::{c_char, c_void};

pub struct Library {
    raw: metal2vulkan::library::Library,
    /// Metal's `functionNames`, without the extern functions of a Core Image kernel library.
    names: Vec<String>,
    extern_names: Vec<String>,
}

pub struct Function {
    /// The function with its constant values, as a pipeline's stage takes it.
    pub descriptor: FunctionDescriptor,
    /// The name it links under, where that is not its own.
    alias: Option<String>,
    /// Made with `MTLFunctionOptionCompileToBinary`, as a pipeline's binary functions must be.
    precompiled: bool,
}

impl Library {
    fn new(bytes: &[u8]) -> Result<Library, String> {
        let raw = metal2vulkan::library::Library::from_metallib(bytes).map_err(failed("new_library_with_data"))?;
        let named = |wanted: bool| {
            (raw.functions())
                .filter(move |info| (info.stage == FunctionStage::Extern) == wanted)
                .map(|info| info.name.to_string())
        };
        let names = named(false).collect();
        let mut extern_names: Vec<String> = named(true).collect();
        // Nearer Metal's order than the table's.
        extern_names.reverse();
        Ok(Library {
            raw,
            names,
            extern_names,
        })
    }

    /// The function `name`; `values` specializes it.
    fn function(&self, name: &str, values: Option<FunctionConstantValues>) -> Result<Function, String> {
        if self.raw.library_type() == LibraryType::Dynamic {
            return Err("a dynamic library's functions are no pipeline's stage".to_string());
        }
        let function = self.raw.function(name).map_err(|error| format!("{error:?}"))?;
        let mut descriptor = FunctionDescriptor::new(function).with_specialized(values.is_some());
        descriptor.constants = values.unwrap_or_else(FunctionConstantValues::defaults);
        Ok(Function {
            descriptor,
            alias: None,
            precompiled: false,
        })
    }
}

impl Function {
    fn linked(&self) -> LinkedFunction {
        let mut linked = LinkedFunction::new(self.descriptor.function.clone())
            .with_constants(self.descriptor.constants.clone())
            .with_specialized(self.descriptor.specialized)
            .with_precompiled(self.precompiled);
        linked.specialized_name = self.alias.clone();
        linked
    }

    /// The function as a pipeline's stage that links `public` and `private` functions.
    pub fn stage(&self, public: &[*mut Function], private: &[*mut Function]) -> Result<FunctionDescriptor, String> {
        let mut linked = LinkedFunctions::new();
        for &function in public.iter().filter(|function| !function.is_null()) {
            linked = linked.with_function(get(function)?.linked());
        }
        for &function in private.iter().filter(|function| !function.is_null()) {
            linked = linked.with_private_function(get(function)?.linked());
        }
        Ok(self.descriptor.clone().with_linked(linked))
    }
}

#[no_mangle]
pub extern "C" fn xm2v_library_new_with_data(dev: *mut Device, bytes: *const c_void, len: usize) -> *mut Library {
    made(|| {
        get(dev)?;
        match slice(bytes.cast::<u8>(), len) {
            [] => Err("empty library data".to_string()),
            bytes => Library::new(bytes),
        }
    })
}

#[no_mangle]
pub extern "C" fn xm2v_library_release(lib: *mut Library) {
    release(lib);
}

#[no_mangle]
pub extern "C" fn xm2v_library_function_count(lib: *const Library) -> usize {
    guard(0, || Ok(get(lib)?.names.len()))
}

#[no_mangle]
pub extern "C" fn xm2v_library_function_name_at(
    lib: *const Library,
    index: usize,
    out: *mut c_char,
    size: usize,
) -> usize {
    guard(0, || {
        let name = get(lib)?.names.get(index);
        Ok(copy_str(name.ok_or_else(|| format!("function index {index} out of bounds"))?, out, size))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_library_extern_function_count(lib: *const Library) -> usize {
    guard(0, || Ok(get(lib)?.extern_names.len()))
}

#[no_mangle]
pub extern "C" fn xm2v_library_extern_function_name_at(
    lib: *const Library,
    index: usize,
    out: *mut c_char,
    size: usize,
) -> usize {
    guard(0, || {
        let name = get(lib)?.extern_names.get(index);
        Ok(copy_str(name.ok_or_else(|| format!("extern function index {index} out of bounds"))?, out, size))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_library_new_function(lib: *mut Library, name: *const c_char) -> *mut Function {
    made(|| {
        let name = string(name).ok_or("empty function name")?;
        (get(lib)?.function(&name, None)).map_err(|why| format!("new_function({name}): {why}"))
    })
}

/// `newExternFunctionWithName:`, which answers any of the library's functions, as Metal's does.
#[no_mangle]
pub extern "C" fn xm2v_library_new_extern_function(lib: *mut Library, name: *const c_char) -> *mut Function {
    made(|| {
        let name = string(name).ok_or("empty extern function name")?;
        (get(lib)?.function(&name, None)).map_err(|why| format!("new_extern_function({name}): {why}"))
    })
}

fn constant_values(constants: *const Xm2vConstant, count: u32) -> Result<FunctionConstantValues, String> {
    let mut values = FunctionConstantValues::defaults();
    for constant in slice(constants, count as usize) {
        let ty = raw_enum::<DataType>(constant.data_type, "DataType")?;
        let value = FunctionConstantValue::new(ty, slice(constant.bytes.cast::<u8>(), constant.length));
        values = match string(constant.name) {
            Some(name) => values.with_name(name, value),
            None => values.with_index(constant.index, value),
        };
    }
    Ok(values)
}

/// The bytes of a function constant of the raw `MTLDataType` `ty`, 0 for one that takes no value. Metal numbers each
/// scalar's vectors of one to four lanes one after another.
fn constant_bytes(ty: u32) -> usize {
    let (first, scalar) = match ty {
        3..=6 => (3, 4),       // float
        16..=19 => (16, 2),    // half
        29..=32 => (29, 4),    // int
        33..=36 => (33, 4),    // uint
        37..=40 => (37, 2),    // short
        41..=44 => (41, 2),    // ushort
        45..=48 => (45, 1),    // char
        49..=52 => (49, 1),    // uchar
        53..=56 => (53, 1),    // bool
        81..=84 => (81, 8),    // long
        85..=88 => (85, 8),    // ulong
        121..=124 => (121, 2), // bfloat
        _ => return 0,
    };
    (ty - first + 1) as usize * scalar
}

/// Gives each constant that the function `name` declares and `values` leaves out the value zero.
fn zero_the_rest(library: &Library, name: &str, values: &mut FunctionConstantValues) -> Result<(), String> {
    let function = library.raw.function(name).map_err(failed("new_function"))?;
    let declared = function.function_constants_dictionary().map_err(failed("function_constants_dictionary"))?;
    for (key, constant) in declared {
        let index = constant.index();
        let bytes = constant_bytes(constant.data_type().as_raw());
        if bytes > 0 && !values.by_name.contains_key(&key) && !values.by_index.contains_key(&index) {
            values.by_index.insert(index, FunctionConstantValue::new(constant.data_type(), vec![0; bytes]));
        }
    }
    Ok(())
}

#[no_mangle]
pub extern "C" fn xm2v_library_new_function_specialized(
    lib: *mut Library,
    name: *const c_char,
    constants: *const Xm2vConstant,
    count: u32,
) -> *mut Function {
    made(|| {
        let name = string(name).ok_or("empty function name")?;
        (get(lib)?.function(&name, Some(constant_values(constants, count)?)))
            .map_err(|why| format!("new_function_specialized({name}): {why}"))
    })
}

#[no_mangle]
pub extern "C" fn xm2v_library_new_function_specialized_zero_rest(
    lib: *mut Library,
    name: *const c_char,
    constants: *const Xm2vConstant,
    count: u32,
) -> *mut Function {
    made(|| {
        let library = get(lib)?;
        let name = string(name).ok_or("empty function name")?;
        let mut values = constant_values(constants, count)?;
        zero_the_rest(library, &name, &mut values)?;
        (library.function(&name, Some(values)))
            .map_err(|why| format!("new_function_specialized_zero_rest({name}): {why}"))
    })
}

/// `newFunctionWithDescriptor:error:`. Metal links what this call makes as a specialized function, with constant values
/// or without.
#[no_mangle]
pub extern "C" fn xm2v_library_new_function_with_descriptor(
    lib: *mut Library,
    name: *const c_char,
    specialized_name: *const c_char,
    constants: *const Xm2vConstant,
    count: u32,
    options: u64,
) -> *mut Function {
    made(|| {
        let name = string(name).ok_or("empty function name")?;
        let options = raw_enum::<FunctionOptions>(options, "FunctionOptions")?;
        let values = constant_values(constants, count)?;
        let function = (get(lib)?.function(&name, Some(values)))
            .map_err(|why| format!("new_function_with_descriptor({name}): {why}"))?;
        Ok(Function {
            alias: string(specialized_name),
            precompiled: options.contains(FunctionOptions::COMPILE_TO_BINARY),
            ..function
        })
    })
}

#[no_mangle]
pub extern "C" fn xm2v_function_release(f: *mut Function) {
    release(f);
}

#[no_mangle]
pub extern "C" fn xm2v_function_type(f: *const Function) -> u32 {
    guard(0, || {
        // Constant values change only which attributes a function takes, never its type.
        let function = &get(f)?.descriptor.function;
        let properties = function.properties(&Budget::standard()).map_err(failed("function_type"))?;
        Ok(properties.function_type().as_raw())
    })
}
