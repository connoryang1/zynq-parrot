
proc vivado_env_default { var def } {
    if {[info exists ::env(${var})]} {
        return $::env(${var})
    } else {
        return ${def}
    }
}

proc vivado_read_xdc { xdc_dir boardname } {
    set file_name [file normalize "${xdc_dir}/board.${boardname}.xdc"]
    set file_added [add_files -norecurse -fileset [get_filesets constrs_1] [list "${file_name}"]]
    set file_obj [get_files -of_objects [get_filesets constrs_1] [list "*${file_name}"]]
    set_property -name "file_type" -value "XDC" -objects ${file_obj}
}

proc vivado_find_hwh { proj_bd } {
    set hwh_files [exec find -name *_bd_1.hwh]

    foreach h ${hwh_files} {
        set f [open ${h}]

        set search1 "*processing_system7_0*"
        set search2 "*zynq_ultra_ps_e_0*"
        while {[gets ${f} line] >= 0} {
            if {[string match ${search1} ${line}]} {
                puts "PS found: ${search1} ${h}\n"
                return ${h}
            }
            if {[string match ${search2} ${line}]} {
                puts "PS found: ${search2} ${h}\n"
                return ${h}
            }
        }
    }

    return [get_files ${proj_bd}.hwh]
}

# TODO: Generalize
proc vivado_gen_map { proj_hwh proj_map } {
    set f [open ${proj_hwh} "r"]
    set m [open ${proj_map} "w"]
    set search "*MEMRANGE*"
    while {[gets ${f} line] >= 0} {
        if {[string match ${search} ${line}]} {
            regexp -nocase -line -- {BASEVALUE="(.*?)"} ${line} value base
            regexp -nocase -line -- {([A-Z][A-Z][0-9])_AXI} ${line} value port
            puts "Found Port ${port}: ${base}"
            puts -nonewline $m "-D${port}_ADDR_BASE=${base} "
        }
    }
    close $m
    close $f
}

proc vivado_create_bd_design { proj_bd } {
    create_bd_design ${proj_bd}
    open_bd_design ${proj_bd}.bd
    set_property ip_repo_paths ip_repo [current_project]
    update_ip_catalog
}

proc vivado_save_bd_design { proj_name proj_bd } {
    regenerate_bd_layout
    assign_bd_address
    validate_bd_design
    set wrap_file [make_wrapper -force -top -files [get_files ${proj_bd}.bd]]
    add_files ${wrap_file} -fileset sources_1
    set_property synth_checkpoint_mode None [get_files ${proj_bd}.bd]
    set_property top [get_files ${wrap_file}] [get_filesets sources_1]
    update_compile_order -quiet -fileset sources_1
    save_bd_design
}

proc vivado_elab_wrap { do_elab proj_bd } {
    if {${do_elab}} {
        set_property synth_checkpoint_mode None [get_files ${proj_bd}.bd]
        generate_target all [get_files ${proj_bd}.bd]
        synth_design -rtl -rtl_skip_constraints -rtl_skip_mlo -name rtl_1
    }
}

proc vivado_synth_wrap { do_synth threads } {
    if {${do_synth}} {
        # ``launch_runs -jobs`` schedules independent runs but does not raise
        # the worker count inside the one synth run in this flow.  Keep both
        # limits aligned with the explicitly recorded host cap.
        set_param general.maxThreads ${threads}
        set strategy [vivado_env_default SYNTH_STRATEGY ""]
        if {${strategy} ne ""} {
            puts "BSG-INFO: synthesis strategy ${strategy}"
            set_property strategy ${strategy} [get_runs synth_1]
        }
        set_property STEPS.SYNTH_DESIGN.ARGS.FLATTEN_HIERARCHY rebuilt [get_runs synth_1]
        set_property STEPS.SYNTH_DESIGN.ARGS.RETIMING true [get_runs synth_1]
        launch_runs synth_1 -jobs ${threads}
        wait_on_run synth_1
        open_run synth_1 -name synth_1
    }
}

proc vivado_impl_wrap { do_impl threads } {
    if {${do_impl}} {
        # See vivado_synth_wrap: implementation is likewise a single run.
        set_param general.maxThreads ${threads}
        set strategy [vivado_env_default IMPL_STRATEGY ""]
        if {${strategy} ne ""} {
            puts "BSG-INFO: implementation strategy ${strategy}"
            set_property strategy ${strategy} [get_runs impl_1]
        }
        launch_runs impl_1 -to_step write_bitstream -jobs ${threads}
        wait_on_run impl_1
        open_run impl_1 -name impl_1
    }
}

proc vivado_save_handoff { do_handoff proj_name proj_bd } {
    if {${do_handoff}} {
        file copy ${proj_name}.runs/impl_1/${proj_bd}_wrapper.bit ${proj_bd}.bit
        file copy ${proj_name}.runs/impl_1/${proj_bd}_wrapper.tcl ${proj_bd}.tcl
        file copy [vivado_find_hwh ${proj_bd}] ${proj_bd}.hwh
        vivado_gen_map ${proj_bd}.hwh ${proj_bd}.map
    }
}

proc vivado_add_bd_parameter { name def } {
    ipx::add_user_parameter ${name} [ipx::current_core]
    set_property value_resolve_type user [ipx::get_user_parameters ${name} -of_objects [ipx::current_core]]
    ipgui::add_param -name "${name}" -component [ipx::current_core]
    set_property display_name {} [ipgui::get_guiparamspec -name "${name}" -component [ipx::current_core] ]
    set_property tooltip {} [ipgui::get_guiparamspec -name "${name}" -component [ipx::current_core] ]
    set_property widget {textEdit} [ipgui::get_guiparamspec -name "${name}" -component [ipx::current_core] ]
    set_property value_format long [ipx::get_user_parameters "${name}" -of_objects [ipx::current_core]]
    set_property value ${def} [ipx::get_user_parameters "${name}" -of_objects [ipx::current_core]]
}


# Environment entries are not Verilog defines. Apply only the experiment's
# explicit allowlist to BOTH the source IP and the final integrating project.
# The latter matters for a BD packaged with imported HDL and no synthesis DCP.
proc vivado_experiment_defines {} {
    set names {BP_RETAINED_BUFFER BP_RETAINED_I_LINES BP_RETAINED_D_LINES BP_RETAINED_SETS}
    set present 0
    foreach name $names { if {[info exists ::env($name)]} { incr present } }
    if {$present != 0 && $present != [llength $names]} {
        error "incomplete retained-buffer Verilog configuration"
    }
    set result [list]
    foreach name [concat $names {BP_RETAINED_OBSERVE BP_AXI_RESPONSE_DELAY BP_CACHE_MISS_TRACE BP_ZP_L2_SETS BP_ZP_DCACHE_PF_FULL BP_ZP_DCACHE_PF_ELS BP_ZP_L2_BANKS BP_REPLAY_INSTALL BP_ICACHE_PF_ELS BP_DREPLAY_ENTRIES BP_IPREFIX_ENTRIES BP_ICACHE_KWAYS}] {
        if {![info exists ::env($name)]} { continue }
        set value $::env($name)
        if {![regexp {^(0|[1-9][0-9]*)$} $value]} {
            error "$name must be a canonical nonnegative integer, got '$value'"
        }
        if {$name in {BP_RETAINED_BUFFER BP_RETAINED_OBSERVE BP_CACHE_MISS_TRACE BP_ZP_DCACHE_PF_FULL BP_REPLAY_INSTALL} && $value > 1} {
            error "$name must be 0 or 1"
        }
        if {$name eq "BP_ICACHE_KWAYS" && $value > 7} {
            error "$name must be in 0..7"
        }
        if {$name eq "BP_AXI_RESPONSE_DELAY" && $value > 384} {
            error "$name must be in 0..384"
        }
        if {$name in {BP_RETAINED_I_LINES BP_RETAINED_D_LINES} && $value > 65535} {
            error "$name exceeds the 16-bit reported line count"
        }
        if {$name eq "BP_ZP_L2_SETS" && ($value < 1 || $value > 4096 || ($value & ($value-1)) != 0)} {
            error "$name must be a power of two in 1..4096"
        }
        if {$name eq "BP_RETAINED_SETS" && ($value < 1 || $value > 32768 || ($value & ($value-1)) != 0)} {
            error "$name must be a power of two in 1..32768"
        }
        lappend result "$name=$value"
    }
    if {[info exists ::env(BP_PREFETCH_OUTSTANDING)]} {
        set value $::env(BP_PREFETCH_OUTSTANDING)
        if {![regexp {^[1-9][0-9]*$} $value] || $value > 63} {
            error "BP_PREFETCH_OUTSTANDING must be in 1..63, got '$value'"
        }
        lappend result "BP_PREFETCH_OUTSTANDING=$value"
    }
    # Boolean RTL feature flags (Makefile DEFINES without a value arrive as
    # DEFINED). Before 2026-11-28 these were silently dropped, so three replay
    # board images ran without the prefetch AXI bypass and the replay options.
    set flags {BP_PREFETCH_AXI_BYPASS BP_ICACHE_PREFETCH_BYPASS BP_REPLAY_HOLD_ON_DEMAND
               BP_REPLAY_FAST_SCAN BP_REPLAY_PROTECT BP_REPLAY_CHAIN BP_REPLAY_ICACHE_NODRAIN
               BP_PREFETCH_SINGLE_ID BP_PREFETCH_OBSERVE BP_NO_FPU BP_ZP_LEAN BP_L2_FILTER_BACKPRESSURE BP_L2_FILTER_STATUS BP_FREEZE_OBSERVE BP_MISS_LOG BP_REPLAY_WIDE_FILL BP_REPLAY_IMERGE BP_REPLAY_HWREC}
    foreach name $flags {
        if {![info exists ::env($name)]} { continue }
        if {$::env($name) ne "DEFINED"} {
            error "$name is a flag; expected DEFINED, got '$::env($name)'"
        }
        lappend result $name
    }
    # Any other BP_* flag would be dropped the same way: fail instead.
    foreach name [array names ::env BP_*] {
        if {$::env($name) eq "DEFINED" && $name ni $flags} {
            error "BP_* flag $name is not forwarded to Verilog; add it to vivado_experiment_defines"
        }
    }
    return $result
}

proc vivado_apply_experiment_defines {} {
    set requested [vivado_experiment_defines]
    if {[llength $requested] == 0} { return }
    set fileset [get_filesets sources_1]
    set effective [get_property verilog_define $fileset]
    foreach entry $requested {
        set name [lindex [split $entry =] 0]
        foreach old $effective {
            if {[lindex [split $old =] 0] eq $name && $old ne $entry} {
                error "conflicting Verilog define $old versus $entry"
            }
        }
        if {$entry ni $effective} { lappend effective $entry }
    }
    set_property verilog_define $effective $fileset
    set actual [get_property verilog_define $fileset]
    foreach entry $requested {
        if {$entry ni $actual} { error "Vivado lost requested Verilog define $entry" }
    }
    puts "BP-EXPERIMENT-CONFIG: project=[current_project] effective=$actual"
}

proc vivado_create_design { vpackages vsources vincludes } {
    # TODO: Hardcoded BASEJUMP_STL_DIR
    set hard_root $::env(BASEJUMP_STL_DIR)/hard/ultrascale_plus

    set include_dirs ${vincludes}
    lappend include_dirs ${hard_root}/bsg_async
    lappend include_dirs ${hard_root}/bsg_link
    lappend include_dirs ${hard_root}/bsg_mem
    lappend include_dirs ${hard_root}/bsg_misc
    set_property include_dirs ${include_dirs} [get_filesets sources_1]

    foreach i ${include_dirs} {
        puts "BSG-INFO: include directory $i"
    }

    set final_vsources ${vpackages}
    foreach f ${vsources} {
       set harden ""
       set vbase [file tail $f]
       foreach h [glob ${hard_root}/*/*.sv] {
          set hbase [file tail $h]
          if {${vbase} == ${hbase}} {
              set harden ${h}
              break
          }
       }
       if {${harden}!=""} {
          puts "BSG-INFO: Hardening ${vbase}"
          lappend final_vsources ${harden}
       } else {
          puts "BSG-INFO: ${vbase}"
          lappend final_vsources ${f}
       }
    }

    add_files -norecurse -fileset sources_1 -scan_for_includes ${final_vsources}

    set_property -quiet file_type "SystemVerilog" [get_files -quiet *pkg*]
    set_property -quiet file_type "SystemVerilog" [get_files -quiet *.v]
    set_property -quiet file_type "SystemVerilog" [get_files -quiet *.sv]
    set_property -quiet file_type "Verilog Header" [get_files -quiet *.vi]
    set_property -quiet file_type "Verilog Header" [get_files -quiet *.vh]
    set_property -quiet file_type "Verilog Header" [get_files -quiet *.svh]
    set_property -quiet file_type "Verilog" [get_files -quiet top.v]

    set_property top top [get_filesets sources_1]

    # The context-cache dimensions are preprocessor overrides, not IP
    # parameters.  Make propagates them into vivado.tcl, but Vivado does not
    # infer them from the environment when packaging an IP.  Apply them only
    # when the generated collateral selects e_bp_custom_cfg.  The PYNQ TCL
    # always exports these environment variables; applying them to the static
    # e_bp_unicore_zynqparrot_cfg would perturb a configuration that does not
    # consume the custom aviary parameters.
    set context_define_names [list \
        BP_CUSTOM_BASE_CFG BP_NUM_THREADS BP_NUM_CONTEXTS BRANCH_METADATA_FWD_WIDTH]
    set context_defines [list]
    foreach define_name ${context_define_names} {
        if {[info exists ::env(${define_name})]} {
            lappend context_defines "${define_name}=$::env(${define_name})"
        }
    }
    set selected_custom_cfg 0
    set cfg_pkg_files [get_files -quiet bsg_blackparrot_pkg.sv]
    foreach cfg_pkg ${cfg_pkg_files} {
        set cfg_fd [open ${cfg_pkg} r]
        set cfg_text [read ${cfg_fd}]
        close ${cfg_fd}
        if {[regexp {bp_cfg_gp\s*=\s*e_bp_custom_cfg} ${cfg_text}]} {
            set selected_custom_cfg 1
        }
    }

    if {[llength ${context_defines}] > 0 && ${selected_custom_cfg}} {
        if {[llength ${context_defines}] != [llength ${context_define_names}]} {
            error "incomplete context-cache Verilog defines: ${context_defines}"
        }
        set fileset [get_filesets sources_1]
        set_property verilog_define [concat [get_property verilog_define ${fileset}] ${context_defines}] ${fileset}
        puts "BP-CONTEXT-CONFIG: applied Verilog defines ${context_defines}"
    } elseif {[llength ${context_defines}] > 0} {
        puts "BP-CONTEXT-CONFIG: static cfg selected; ignored custom Verilog defines"
    }

    vivado_apply_experiment_defines
    update_compile_order -verbose -fileset sources_1
}

proc vivado_customize_ip { proj_bd ip_name ip_script args } {
    ipx::unload_core ip_repo/${ip_name}/component.xml
    ipx::edit_ip_in_project -upgrade true -name tmp_edit_project -directory ip_repo ip_repo/${ip_name}/component.xml
    vivado_apply_experiment_defines

    source -verbose ${ip_script}
    vivado_ipx_customize ${args}

    set_property core_revision 1 [ipx::current_core]
    ipx::update_source_project_archive -component [ipx::current_core]
    ipx::create_xgui_files [ipx::current_core]
    ipx::update_checksums [ipx::current_core]
    ipx::save_core [ipx::current_core]
    ipx::move_temp_component_back -component [ipx::current_core]
    close_project -delete
    set_property ip_repo_paths ip_repo [current_project]
    update_ip_catalog
}

proc vivado_package_ip { proj_bd ip_name ip_script } {
    ipx::package_project -root_dir ip_repo/${ip_name} -vendor user.org -library user -taxonomy /UserIP -import_files -module ${proj_bd}
    set_property display_name ${ip_name}_v1_0 [ipx::current_core]
    set_property description ${ip_name}_v1_0 [ipx::current_core]
    set_property name ${ip_name} [ipx::current_core]
    ipx::add_file_group -type xilinx_blockdiagram {} [ipx::current_core]
    file mkdir ip_repo/${ip_name}/bd
    file copy -force ${ip_script} ip_repo/${ip_name}/bd/bd.tcl
    ipx::add_file bd/bd.tcl [ipx::get_file_groups xilinx_blockdiagram -of_objects [ipx::current_core]]
    ipx::save_core [ipx::current_core]
    set_property ip_repo_paths ip_repo [current_project]
    update_ip_catalog
}

proc vivado_create_ip_proj { proj_name proj_bd ip_name part ip_script args } {
    create_project -force ${proj_name} [pwd] -part ${part}
    vivado_apply_experiment_defines
    vivado_create_bd_design ${proj_bd}
    source -verbose ${ip_script}
    vivado_create_ip ${args}
    vivado_save_bd_design ${proj_name} ${proj_bd}
}
